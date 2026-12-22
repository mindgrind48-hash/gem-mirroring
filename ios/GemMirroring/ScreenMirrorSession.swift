import Foundation
import Combine
import Network
import CoreImage
import CoreMedia
import CoreVideo
import ImageIO
import UniformTypeIdentifiers
import GemMirroringProtocol
@preconcurrency import ScreenCaptureKit

@MainActor
final class ScreenMirrorSession: NSObject, ObservableObject, @preconcurrency SCContentSharingPickerObserver, @preconcurrency SCStreamDelegate {
    @Published private(set) var status = "Start the receiver on Windows, then enter its IPv4 address."

    private let picker = SCContentSharingPicker.shared
    private var connection: NWConnection?
    private var stream: SCStream?
    private var frameSender: ScreenFrameSender?
    private var pickerActivated = false

    func start(host: String) {
        let trimmedHost = host.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmedHost.isEmpty else {
            status = "Enter the Windows PC's IPv4 address."
            return
        }

        guard connection == nil else {
            status = "A connection is already active. Stop it before reconnecting."
            return
        }

        status = "Connecting to \(trimmedHost):49000…"
        let newConnection = NWConnection(
            host: NWEndpoint.Host(trimmedHost),
            port: NWEndpoint.Port(rawValue: 49000)!,
            using: .tcp
        )
        connection = newConnection

        newConnection.stateUpdateHandler = { [weak self] state in
            Task { @MainActor [weak self] in
                guard let self else { return }
                switch state {
                case .ready:
                    self.status = "PC connected. Choose Entire Screen in the Apple sharing picker."
                    self.presentSharingPicker()
                case .failed(let error):
                    self.status = "PC connection failed: \(error.localizedDescription)"
                    self.connection?.cancel()
                    self.connection = nil
                case .waiting(let error):
                    self.status = "Waiting for the PC receiver: \(error.localizedDescription)"
                case .cancelled:
                    if self.stream == nil {
                        self.status = "Disconnected."
                    }
                default:
                    break
                }
            }
        }
        newConnection.start(queue: DispatchQueue(label: "com.gemmirroring.network"))
    }

    func stop() {
        if pickerActivated {
            picker.remove(self)
            picker.isActive = false
            pickerActivated = false
        }

        let oldStream = stream
        stream = nil
        frameSender = nil
        connection?.cancel()
        connection = nil

        if let oldStream {
            Task {
                try? await oldStream.stopCapture()
            }
        }
        status = "Mirroring stopped."
    }

    private func presentSharingPicker() {
        guard !pickerActivated else { return }
        picker.add(self)
        picker.isActive = true

        var configuration = SCContentSharingPickerConfiguration()
        configuration.showsMicrophoneControl = false
        picker.defaultConfiguration = configuration

        pickerActivated = true
        picker.present()
    }

    func contentSharingPicker(
        _ picker: SCContentSharingPicker,
        didUpdateWith filter: SCContentFilter,
        for existingStream: SCStream?
    ) {
        Task { @MainActor [weak self] in
            await self?.startCapture(using: filter, replacing: existingStream)
        }
    }

    func contentSharingPicker(_ picker: SCContentSharingPicker, didCancelFor existingStream: SCStream?) {
        if existingStream == nil {
            stop()
        }
    }

    func contentSharingPickerStartDidFailWithError(_ error: any Error) {
        status = "Apple's screen-sharing picker failed: \(error.localizedDescription)"
    }

    private func startCapture(using filter: SCContentFilter, replacing existingStream: SCStream?) async {
        guard let connection else {
            status = "The PC connection was lost. Reconnect and try again."
            return
        }

        let oldStream = stream ?? existingStream
        if let oldStream {
            try? await oldStream.stopCapture()
        }

        let configuration = SCStreamConfiguration()
        configuration.width = 1280
        configuration.height = 720
        configuration.scalesToFit = true
        configuration.preservesAspectRatio = true
        configuration.pixelFormat = kCVPixelFormatType_32BGRA
        configuration.minimumFrameInterval = CMTime(value: 1, timescale: 15)
        configuration.queueDepth = 3
        configuration.capturesAudio = false
        configuration.showsCursor = false

        let outputQueue = DispatchQueue(label: "com.gemmirroring.frames", qos: .userInitiated)
        let sender = ScreenFrameSender(connection: connection)
        let newStream = SCStream(filter: filter, configuration: configuration, delegate: self)

        do {
            try newStream.addStreamOutput(sender, type: .screen, sampleHandlerQueue: outputQueue)
            stream = newStream
            frameSender = sender
            try await newStream.startCapture()
            status = "Mirroring is live. Keep the iPhone and PC on the same Wi-Fi network."
        } catch {
            stream = nil
            frameSender = nil
            status = "Could not start screen capture: \(error.localizedDescription)"
        }
    }

    func stream(_ stream: SCStream, didStopWithError error: any Error) {
        Task { @MainActor in
            if self.stream === stream {
                self.stream = nil
                self.frameSender = nil
                self.status = "Screen capture stopped: \(error.localizedDescription)"
            }
        }
    }
}

private final class ScreenFrameSender: NSObject, SCStreamOutput {
    private let connection: NWConnection
    private let imageContext = CIContext(options: [.cacheIntermediates: false])
    private let sendLock = NSLock()
    private var sendInFlight = false
    private var sequenceNumber: UInt32 = 0

    init(connection: NWConnection) {
        self.connection = connection
    }

    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .screen,
              CMSampleBufferDataIsReady(sampleBuffer),
              let pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else {
            return
        }

        let input = CIImage(cvPixelBuffer: pixelBuffer)
        let longestSide = max(input.extent.width, input.extent.height)
        guard longestSide > 0 else { return }

        let scale = min(1.0, 1280.0 / longestSide)
        let scaled = input.transformed(by: CGAffineTransform(scaleX: scale, y: scale))
        guard let cgImage = imageContext.createCGImage(scaled, from: scaled.extent) else { return }

        let jpegData = NSMutableData()
        guard let destination = CGImageDestinationCreateWithData(
            jpegData,
            UTType.jpeg.identifier as CFString,
            1,
            nil
        ) else {
            return
        }
        CGImageDestinationAddImage(
            destination,
            cgImage,
            [kCGImageDestinationLossyCompressionQuality: 0.60] as CFDictionary
        )
        guard CGImageDestinationFinalize(destination) else { return }

        let payload = jpegData as Data
        guard !payload.isEmpty, payload.count <= Int(GemmPacketHeader.maxMediaPayloadBytes) else { return }

        let pts = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sampleBuffer))
        let ptsMicros = pts.isFinite && pts > 0 ? UInt64(pts * 1_000_000) : 0
        let header = GemmPacketHeader(
            messageType: .videoFrame,
            streamId: 1,
            sequenceNumber: sequenceNumber,
            ptsMicros: ptsMicros,
            payloadLength: UInt32(payload.count)
        )
        sequenceNumber &+= 1

        guard var packet = try? header.encode() else { return }
        packet.append(payload)

        sendLock.lock()
        guard !sendInFlight else {
            sendLock.unlock()
            return
        }
        sendInFlight = true
        sendLock.unlock()

        connection.send(content: packet, completion: .contentProcessed { [weak self] _ in
            guard let self else { return }
            self.sendLock.lock()
            self.sendInFlight = false
            self.sendLock.unlock()
        })
    }
}
