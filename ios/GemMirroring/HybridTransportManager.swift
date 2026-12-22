import Foundation
import Network
import GemMirroringProtocol

public struct DiscoveredPcHost: Identifiable, Hashable, Sendable {
    public let id: String
    public let hostName: String
    public let ipv4: String
    public let tcpPort: UInt16

    public init(hostName: String, ipv4: String, tcpPort: UInt16 = 55556) {
        self.id = "\(ipv4):\(tcpPort)"
        self.hostName = hostName
        self.ipv4 = ipv4
        self.tcpPort = tcpPort
    }
}

private struct UdpBeaconPayload: Decodable {
    let magic: String
    let host: String
    let tcpPort: UInt16
    let ips: [String]

    enum CodingKeys: String, CodingKey {
        case magic, host, ips
        case tcpPort = "tcp_port"
    }
}

/// Manages hybrid USB (:55555 usbmuxd) + Wi-Fi (:55556 TCP / :55557 UDP discovery) transport
/// with bounded NSLock-protected send queues and automatic USB priority + Wi-Fi failover.
public final class HybridTransportManager: @unchecked Sendable {
    public static let usbPort: UInt16 = 55555
    public static let wifiTcpPort: UInt16 = 55556
    public static let udpDiscoveryPort: UInt16 = 55557

    private let netQueue = DispatchQueue(label: "com.gemmirroring.mcst.transport", qos: .userInitiated)
    private let lock = NSLock()

    private var usbListener: NWListener?
    private var usbConnection: NWConnection?
    private var wifiConnection: NWConnection?
    private var udpListener: NWListener?

    private var targetWifiHost: String?
    private var targetWifiPort: UInt16 = wifiTcpPort
    private var pendingVideoCount = 0
    private var pendingAudioCount = 0
    private let maxPendingVideo = 3
    private let maxPendingAudio = 6

    private var usbFramer = McstStreamFramer()
    private var wifiFramer = McstStreamFramer()

    public var onTransportStatusChanged: (@Sendable (_ activeTransport: String, _ detail: String) -> Void)?
    public var onDiscoveredHostsChanged: (@Sendable (_ hosts: [DiscoveredPcHost]) -> Void)?
    public var onControlCommandReceived: (@Sendable (_ command: McstControlCommand) -> Void)?

    private var discoveredHosts: [String: DiscoveredPcHost] = [:]

    public init() {}

    public func startServices() {
        startUsbListener()
        startUdpDiscoveryListener()
    }

    public func stopAll() {
        lock.lock()
        let uLis = usbListener
        let uConn = usbConnection
        let wConn = wifiConnection
        let udp = udpListener
        usbListener = nil
        usbConnection = nil
        wifiConnection = nil
        udpListener = nil
        targetWifiHost = nil
        lock.unlock()

        uLis?.cancel()
        uConn?.cancel()
        wConn?.cancel()
        udp?.cancel()
        onTransportStatusChanged?("disconnected", "Stopped")
    }

    public func connectWifi(host: String, port: UInt16 = wifiTcpPort) {
        let trimmed = host.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, let nwPort = NWEndpoint.Port(rawValue: port) else { return }

        lock.lock()
        targetWifiHost = trimmed
        targetWifiPort = port
        let oldWifi = wifiConnection
        wifiConnection = nil
        lock.unlock()
        oldWifi?.cancel()

        let tcpOpts = NWProtocolTCP.Options()
        tcpOpts.noDelay = true
        let params = NWParameters(tls: nil, tcp: tcpOpts)
        let conn = NWConnection(host: NWEndpoint.Host(trimmed), port: nwPort, using: params)

        lock.lock()
        wifiConnection = conn
        wifiFramer = McstStreamFramer()
        lock.unlock()

        conn.stateUpdateHandler = { [weak self] state in
            self?.handleConnectionState(conn, state: state, isUsb: false)
        }
        conn.start(queue: netQueue)
        receiveLoop(on: conn, isUsb: false)
    }

    public func activeTransportName() -> String {
        lock.lock()
        defer { lock.unlock() }
        if usbConnection?.state == .ready { return "usb" }
        if wifiConnection?.state == .ready { return "wifi" }
        return "disconnected"
    }

    public func sendVideo(
        annexB: Data,
        isHEVC: Bool,
        isKeyframe: Bool,
        width: Int,
        height: Int,
        rotation: McstRotation,
        isCameraMode: Bool,
        mirrorHorizontal: Bool,
        timestampMs: UInt64
    ) {
        lock.lock()
        if pendingVideoCount >= maxPendingVideo && !isKeyframe {
            lock.unlock()
            return
        }
        guard let conn = activeReadyConnectionLocked() else {
            lock.unlock()
            return
        }
        pendingVideoCount += 1
        lock.unlock()

        var flags = McstPacketFlags().withRotation(rotation)
        if isKeyframe { flags.insert(.keyframe) }
        if isCameraMode { flags.insert(.cameraMode) }
        if mirrorHorizontal { flags.insert(.mirrorHorizontal) }

        guard let packet = try? McstPacketHeader.encodePacket(
            packetType: isHEVC ? .hevc : .h264,
            flags: flags,
            width: UInt16(clamping: width),
            height: UInt16(clamping: height),
            payload: annexB,
            timestampMs: timestampMs
        ) else {
            decrementVideoPending()
            return
        }

        conn.send(content: packet, completion: .contentProcessed { [weak self] _ in
            self?.decrementVideoPending()
        })
    }

    public func sendAudio(s16LePcm: Data, sampleRate: UInt32, channels: UInt16, isAppAudio: Bool, timestampMs: UInt64) {
        lock.lock()
        if pendingAudioCount >= maxPendingAudio {
            lock.unlock()
            return
        }
        guard let conn = activeReadyConnectionLocked() else {
            lock.unlock()
            return
        }
        pendingAudioCount += 1
        lock.unlock()

        guard let sub = try? McstAudioSubheader(sampleRate: sampleRate, channels: channels, bitDepth: 16).encode() else {
            decrementAudioPending()
            return
        }
        var payload = Data(capacity: sub.count + s16LePcm.count)
        payload.append(sub)
        payload.append(s16LePcm)

        let flags: McstPacketFlags = isAppAudio ? [.appAudio] : []
        guard let packet = try? McstPacketHeader.encodePacket(
            packetType: .pcmAudio,
            flags: flags,
            payload: payload,
            timestampMs: timestampMs
        ) else {
            decrementAudioPending()
            return
        }

        conn.send(content: packet, completion: .contentProcessed { [weak self] _ in
            self?.decrementAudioPending()
        })
    }

    public func sendTelemetry(_ report: McstTelemetryReport) {
        lock.lock()
        guard let conn = activeReadyConnectionLocked() else {
            lock.unlock()
            return
        }
        lock.unlock()

        guard let json = try? JSONEncoder().encode(report),
              let packet = try? McstPacketHeader.encodePacket(
                packetType: .telemetryJson,
                payload: json,
                timestampMs: UInt64(DispatchTime.now().uptimeNanoseconds / 1_000_000)
              ) else { return }

        conn.send(content: packet, completion: .contentProcessed { _ in })
    }

    private func activeReadyConnectionLocked() -> NWConnection? {
        if let usb = usbConnection, usb.state == .ready { return usb }
        if let wifi = wifiConnection, wifi.state == .ready { return wifi }
        return nil
    }

    private func decrementVideoPending() {
        lock.lock()
        pendingVideoCount = max(0, pendingVideoCount - 1)
        lock.unlock()
    }

    private func decrementAudioPending() {
        lock.lock()
        pendingAudioCount = max(0, pendingAudioCount - 1)
        lock.unlock()
    }

    private func startUsbListener() {
        guard let port = NWEndpoint.Port(rawValue: Self.usbPort) else { return }
        let tcpOpts = NWProtocolTCP.Options()
        tcpOpts.noDelay = true
        let params = NWParameters(tls: nil, tcp: tcpOpts)

        do {
            let listener = try NWListener(using: params, on: port)
            listener.newConnectionHandler = { [weak self] incoming in
                self?.acceptUsbConnection(incoming)
            }
            listener.start(queue: netQueue)
            lock.lock()
            usbListener = listener
            lock.unlock()
        } catch {
            onTransportStatusChanged?("disconnected", "USB listener error: \(error.localizedDescription)")
        }
    }

    private func acceptUsbConnection(_ incoming: NWConnection) {
        lock.lock()
        let oldUsb = usbConnection
        usbConnection = incoming
        usbFramer = McstStreamFramer()
        lock.unlock()
        oldUsb?.cancel()

        incoming.stateUpdateHandler = { [weak self] state in
            self?.handleConnectionState(incoming, state: state, isUsb: true)
        }
        incoming.start(queue: netQueue)
        receiveLoop(on: incoming, isUsb: true)
    }

    private func handleConnectionState(_ conn: NWConnection, state: NWConnection.State, isUsb: Bool) {
        switch state {
        case .ready:
            let name = isUsb ? "usb" : "wifi"
            onTransportStatusChanged?(name, isUsb ? "Connected via USB (usbmuxd :55555)" : "Connected via Wi-Fi (:55556)")
        case .failed, .cancelled:
            lock.lock()
            let wasActiveUsb = isUsb && (usbConnection === conn)
            if wasActiveUsb { usbConnection = nil }
            if !isUsb && (wifiConnection === conn) { wifiConnection = nil }
            let savedHost = targetWifiHost
            let savedPort = targetWifiPort
            let active = activeReadyConnectionLocked() != nil
            lock.unlock()

            if wasActiveUsb, let host = savedHost, !active {
                onTransportStatusChanged?("wifi", "USB unplugged — failing over to Wi-Fi \(host)")
                connectWifi(host: host, port: savedPort)
            } else if !active {
                onTransportStatusChanged?("disconnected", "Waiting for USB or Wi-Fi connection")
            }
        default:
            break
        }
    }

    private func receiveLoop(on conn: NWConnection, isUsb: Bool) {
        conn.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, isComplete, error in
            guard let self else { return }
            if let data, !data.isEmpty {
                self.handleIncomingBytes(data, isUsb: isUsb)
            }
            if isComplete || error != nil {
                conn.cancel()
                return
            }
            self.receiveLoop(on: conn, isUsb: isUsb)
        }
    }

    private func handleIncomingBytes(_ data: Data, isUsb: Bool) {
        lock.lock()
        let framer = isUsb ? usbFramer : wifiFramer
        framer.feed(data)
        var parsed: [(McstPacketHeader, Data)] = []
        while let pkt = try? framer.nextPacket() {
            parsed.append(pkt)
        }
        lock.unlock()

        for (header, payload) in parsed where header.packetType == .controlJson {
            if let cmd = try? JSONDecoder().decode(McstControlCommand.self, from: payload) {
                onControlCommandReceived?(cmd)
            }
        }
    }

    private func startUdpDiscoveryListener() {
        guard let port = NWEndpoint.Port(rawValue: Self.udpDiscoveryPort) else { return }
        do {
            let listener = try NWListener(using: .udp, on: port)
            listener.newConnectionHandler = { [weak self] conn in
                conn.start(queue: self?.netQueue ?? .main)
                conn.receiveMessage { data, _, _, _ in
                    if let data,
                       let beacon = try? JSONDecoder().decode(UdpBeaconPayload.self, from: data),
                       beacon.magic == "MCST_PC",
                       let ip = beacon.ips.first {
                        let host = DiscoveredPcHost(hostName: beacon.host, ipv4: ip, tcpPort: beacon.tcpPort)
                        self?.recordDiscoveredHost(host)
                    }
                    conn.cancel()
                }
            }
            listener.start(queue: netQueue)
            lock.lock()
            udpListener = listener
            lock.unlock()
        } catch {
            // Manual IP and QR pairing remain available even if UDP broadcast is blocked
        }
    }

    private func recordDiscoveredHost(_ host: DiscoveredPcHost) {
        lock.lock()
        discoveredHosts[host.id] = host
        let snapshot = discoveredHosts.values.sorted { $0.hostName < $1.hostName }
        lock.unlock()
        onDiscoveredHostsChanged?(snapshot)
    }
}
