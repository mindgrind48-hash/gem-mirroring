import Foundation
import Combine
import Network
import CoreGraphics
import CoreImage
import CoreMedia
import CoreVideo
import ImageIO
import UniformTypeIdentifiers
@preconcurrency import ScreenCaptureKit

@MainActor
final class ScreenMirrorSession: NSObject, ObservableObject, @preconcurrency SCContentSharingPickerObserver, @preconcurrency SCStreamDelegate {
    @Published private(set) var status = "Start the Windows receiver, then enter its IPv4 address."

    private let picker = SCContentSharingPicker.shared
    private var connection: NWConnection?
    private var stream: SCStream?
    private var frameSender: ScreenFrameSender?
    private var pickerActivated = false

    func start(host: String) {
        let address = host.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !address.isEmpty else {
            status = "Enter the Windows PC's IPv4 address."
            return
        }
        guard connection == nil else {
            status = "A connection is already active. Stop it before reconnecting."
            return
        }

        status = "Connecting to \(address):49000…"
        let newConnection = NWConnection(
            host: NWEndpoint.Host(address),
            port: NWEndpoint.Port(rawValue: 49000)!,
            using: .tcp
        )
        connection = newConnection
        newConnection.stateUpdateHandler = { [weak self] state in
            Task { @MainActor [weak self] in
                self?.handleConnectionState(state)
            }
        }
        newConnection.start(queue: DispatchQueue(label: "com.gemmirroring.network"))
    }

    func stop() {
        deactivatePicker()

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

    private func handleConnectionState(_ state: NWConnection.State) {
        switch state {
        case .ready:
            guard picker.isAvailable else {
                stop()
                status = "Screen capture is unavailable on this device or is restricted by iOS."
                return
            }
            status = "PC connected. Approve Entire Screen in Apple's sharing picker."
            presentSharingPicker()
        case .waiting(let error):
            status = "Waiting for Windows receiver: \(error.localizedDescription)"
        case .failed(let error):
            stop()
            status = "PC connection failed: \(error.localizedDescription)"
        case .cancelled:
            if stream == nil {
                status = "Disconnected."
            }
        default:
            break
        }
    }

    private func presentSharingPicker() {
        guard !pickerActivated else { return }

        var configuration = SCContentSharingPickerConfiguration()
        configuration.showsMicrophoneControl = false
        picker.defaultConfiguration = configuration

        picker.add(self)
        picker.isActive = true
        pickerActivated = true
        picker.present()
    }

    private func deactivatePicker() {
        guard pickerActivated else { return }
        picker.remove(self)
        picker.isActive = false
        pickerActivated = false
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
        Task { @MainActor [weak self] in
            guard let self, existingStream == nil else { return }
            self.stop()
        }
    }

    func contentSharingPickerStartDidFailWithError(_ error: any Error) {
        status = "Apple's sharing picker failed: \(error.localizedDescription)"
    }

    private func startCapture(using filter: SCContentFilter, replacing existingStream: SCStream?) async {
        guard let connection else {
            status = "The PC connection was lost. Reconnect and try again."
            return
        }

        let previousStream = stream ?? existingStream
        stream = nil
        frameSender = nil
        if let previousStream {
            try? await previousStream.stopCapture()
        }

        let configuration = SCStreamConfiguration()
        configuration.width = 1280
        configuration.height = 720
        configuration.scalesToFit = true
        configuration.preservesAspectRatio = true
        configuration.pixelFormat = kCVPixelFormatType_32BGRA
        configuration.minimumFrameInterval = CMTime(value: 1, timescale: 15)
        configuration.queueDepth = 2
        configuration.capturesAudio = false

        let sender = ScreenFrameSender(connection: connection)
        let newStream = SCStream(filter: filter, configuration: configuration, delegate: self)
        let outputQueue = DispatchQueue(label: "com.gemmirroring.capture", qos: .userInitiated)

        do {
            try newStream.addStreamOutput(sender, type: .screen, sampleHandlerQueue: outputQueue)
            stream = newStream
            frameSender = sender
            try await newStream.startCapture()
            status = "Mirroring is live. Keep both devices on the same Wi-Fi."
        } catch {
            stream = nil
            frameSender = nil
            status = "Could not start screen capture: \(error.localizedDescription)"
        }
    }

    func stream(_ stream: SCStream, didStopWithError error: any Error) {
        Task { @MainActor [weak self] in
            guard let self, self.stream === stream else { return }
            self.stream = nil
            self.frameSender = nil
            self.status = "Screen capture stopped: \(error.localizedDescription)"
        }
    }
}

private final class ScreenFrameSender: NSObject, SCStreamOutput, @unchecked Sendable {
    private let connection: NWConnection
    private let imageContext = CIContext(options: [.cacheIntermediates: false])
    private let sendLock = NSLock()
    private var sendInFlight = false

    init(connection: NWConnection) {
        self.connection = connection
    }

    func stream(
        _ stream: SCStream,
        didOutputSampleBuffer sampleBuffer: CMSampleBuffer,
        of type: SCStreamOutputType
    ) {
        guard type == .screen,
              CMSampleBufferDataIsReady(sampleBuffer),
              let pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else {
            return
        }

        let input = CIImage(cvPixelBuffer: pixelBuffer)
        let longestSide = max(input.extent.width, input.extent.height)
        guard longestSide > 0 else { return }

        let scale = min(1.0, 1280.0 / longestSide)
        let scaledImage = input.transformed(by: CGAffineTransform(scaleX: scale, y: scale))
        guard let cgImage = imageContext.createCGImage(scaledImage, from: scaledImage.extent) else {
            return
        }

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
            [kCGImageDestinationLossyCompressionQuality: 0.62] as CFDictionary
        )
        guard CGImageDestinationFinalize(destination) else { return }

        let jpeg = jpegData as Data
        guard let packet = try? JpegFrameFraming.makePacket(from: jpeg) else { return }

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
