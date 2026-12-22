import Foundation
import AVFoundation
import Combine
import CoreMedia
import CoreVideo
import UIKit
import GemMirroringProtocol

public enum WebcamLensOption: String, CaseIterable, Sendable {
    case wide = "wide"
    case ultraWide = "ultra_wide"
    case telephoto = "telephoto"
    case front = "front"

    public var displayName: String {
        switch self {
        case .wide: return "Wide (1x)"
        case .ultraWide: return "Ultra-Wide (0.5x)"
        case .telephoto: return "Telephoto"
        case .front: return "Front Selfie"
        }
    }

    public var deviceType: AVCaptureDevice.DeviceType {
        switch self {
        case .wide: return .builtInWideAngleCamera
        case .ultraWide: return .builtInUltraWideCamera
        case .telephoto: return .builtInTelephotoCamera
        case .front: return .builtInWideAngleCamera
        }
    }

    public var position: AVCaptureDevice.Position {
        self == .front ? .front : .back
    }
}

/// Thread-safe main-thread cache for UIDevice.current.orientation so background AVCapture delegates
/// never access UIKit directly.
public final class DeviceOrientationTracker: @unchecked Sendable {
    private let lock = NSLock()
    private var cachedRotation: McstRotation = .deg0
    private var observer: NSObjectProtocol?

    @MainActor
    public init() {
        UIDevice.current.beginGeneratingDeviceOrientationNotifications()
        updateCachedRotation()
        observer = NotificationCenter.default.addObserver(
            forName: UIDevice.orientationDidChangeNotification,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.updateCachedRotation()
            }
        }
    }

    deinit {
        if let observer {
            NotificationCenter.default.removeObserver(observer)
        }
    }

    @MainActor
    private func updateCachedRotation() {
        let rot: McstRotation
        switch UIDevice.current.orientation {
        case .portrait: rot = .deg0
        case .landscapeLeft: rot = .deg90Cw
        case .portraitUpsideDown: rot = .deg180
        case .landscapeRight: rot = .deg90Ccw
        default: return
        }
        lock.lock()
        cachedRotation = rot
        lock.unlock()
    }

    public func currentRotation() -> McstRotation {
        lock.lock()
        defer { lock.unlock() }
        return cachedRotation
    }
}

private final class CameraCaptureWorker: NSObject, @unchecked Sendable, AVCaptureVideoDataOutputSampleBufferDelegate {
    let captureSession = AVCaptureSession()
    let sessionQueue = DispatchQueue(label: "com.gemmirroring.camera.session", qos: .userInitiated)
    private let videoOutput = AVCaptureVideoDataOutput()
    private let orientationTracker: DeviceOrientationTracker

    private var activeDevice: AVCaptureDevice?
    private var activeInput: AVCaptureDeviceInput?
    private var encoder: HardwareVideoEncoder?
    private var mirrorSelfie = true

    var onStatusUpdate: (@Sendable (_ running: Bool, _ maxZoom: Double, _ message: String) -> Void)?

    init(orientationTracker: DeviceOrientationTracker) {
        self.orientationTracker = orientationTracker
        super.init()
    }

    func start(lens: WebcamLensOption, fps: Int, prefer4K: Bool, encoder: HardwareVideoEncoder, mirrorSelfie: Bool) {
        sessionQueue.async { [weak self] in
            guard let self else { return }
            self.encoder = encoder
            self.mirrorSelfie = mirrorSelfie
            self.configureAndStart(lens: lens, fps: fps, prefer4K: prefer4K)
        }
    }

    func stop() {
        sessionQueue.async { [weak self] in
            guard let self else { return }
            if self.captureSession.isRunning {
                self.captureSession.stopRunning()
            }
            self.onStatusUpdate?(false, 10.0, "4K Webcam stopped")
        }
    }

    func setMirrorSelfie(_ enabled: Bool) {
        sessionQueue.async { [weak self] in
            self?.mirrorSelfie = enabled
        }
    }

    func setZoom(_ zoom: Double) {
        sessionQueue.async { [weak self] in
            guard let device = self?.activeDevice else { return }
            do {
                try device.lockForConfiguration()
                let clamped = max(1.0, min(Double(device.activeFormat.videoMaxZoomFactor), min(15.0, zoom)))
                device.videoZoomFactor = CGFloat(clamped)
                device.unlockForConfiguration()
            } catch {}
        }
    }

    func setTorch(_ enabled: Bool) {
        sessionQueue.async { [weak self] in
            guard let device = self?.activeDevice, device.hasTorch else { return }
            do {
                try device.lockForConfiguration()
                device.torchMode = enabled ? .on : .off
                device.unlockForConfiguration()
            } catch {}
        }
    }

    func setExposureLock(_ locked: Bool) {
        sessionQueue.async { [weak self] in
            guard let device = self?.activeDevice else { return }
            let target: AVCaptureDevice.ExposureMode = locked ? .locked : .continuousAutoExposure
            guard device.isExposureModeSupported(target) else { return }
            try? device.lockForConfiguration()
            device.exposureMode = target
            device.unlockForConfiguration()
        }
    }

    func setFocusLock(_ locked: Bool) {
        sessionQueue.async { [weak self] in
            guard let device = self?.activeDevice else { return }
            let target: AVCaptureDevice.FocusMode = locked ? .locked : .continuousAutoFocus
            guard device.isFocusModeSupported(target) else { return }
            try? device.lockForConfiguration()
            device.focusMode = target
            device.unlockForConfiguration()
        }
    }

    private func configureAndStart(lens: WebcamLensOption, fps: Int, prefer4K: Bool) {
        let discovery = AVCaptureDevice.DiscoverySession(
            deviceTypes: [lens.deviceType, .builtInWideAngleCamera],
            mediaType: .video,
            position: lens.position
        )
        guard let device = discovery.devices.first ?? AVCaptureDevice.default(for: .video) else {
            onStatusUpdate?(false, 10.0, "Camera device unavailable")
            return
        }

        captureSession.beginConfiguration()
        captureSession.sessionPreset = .inputPriority

        if let existingInput = activeInput {
            captureSession.removeInput(existingInput)
            activeInput = nil
        }

        guard let input = try? AVCaptureDeviceInput(device: device), captureSession.canAddInput(input) else {
            captureSession.commitConfiguration()
            onStatusUpdate?(false, 10.0, "Failed to open camera input")
            return
        }
        captureSession.addInput(input)
        activeInput = input
        activeDevice = device

        let desiredW = prefer4K ? 3840 : 1920
        let desiredFps = Double(max(30, min(60, fps)))
        let matchingFormat = device.formats
            .filter { format in
                let dims = CMVideoFormatDescriptionGetDimensions(format.formatDescription)
                let supportsFps = format.videoSupportedFrameRateRanges.contains {
                    $0.minFrameRate <= desiredFps && desiredFps <= $0.maxFrameRate
                }
                return Int(dims.width) <= desiredW && supportsFps
            }
            .max { a, b in
                let da = CMVideoFormatDescriptionGetDimensions(a.formatDescription)
                let db = CMVideoFormatDescriptionGetDimensions(b.formatDescription)
                return Int(da.width) * Int(da.height) < Int(db.width) * Int(db.height)
            }

        do {
            try device.lockForConfiguration()
            if let matchingFormat {
                device.activeFormat = matchingFormat
            }
            // Validate FPS strictly against activeFormat.videoSupportedFrameRateRanges before touching frame durations
            let validRange = device.activeFormat.videoSupportedFrameRateRanges.first {
                $0.minFrameRate <= desiredFps && desiredFps <= $0.maxFrameRate
            } ?? device.activeFormat.videoSupportedFrameRateRanges.first

            if let range = validRange {
                let clampedFps = max(range.minFrameRate, min(range.maxFrameRate, desiredFps))
                let duration = CMTime(value: 1, timescale: CMTimeScale(clampedFps.rounded()))
                device.activeVideoMinFrameDuration = duration
                device.activeVideoMaxFrameDuration = duration
            }
            device.unlockForConfiguration()
        } catch {}

        videoOutput.videoSettings = [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
        ]
        videoOutput.alwaysDiscardsLateVideoFrames = true
        videoOutput.setSampleBufferDelegate(self, queue: sessionQueue)
        if !captureSession.outputs.contains(videoOutput), captureSession.canAddOutput(videoOutput) {
            captureSession.addOutput(videoOutput)
        }

        captureSession.commitConfiguration()
        if !captureSession.isRunning {
            captureSession.startRunning()
        }

        let dims = CMVideoFormatDescriptionGetDimensions(device.activeFormat.formatDescription)
        let maxZoom = min(15.0, Double(device.activeFormat.videoMaxZoomFactor))
        onStatusUpdate?(true, maxZoom, "4K Webcam active: \(dims.width)×\(dims.height)")
    }

    func captureOutput(
        _ output: AVCaptureOutput,
        didOutput sampleBuffer: CMSampleBuffer,
        from connection: AVCaptureConnection
    ) {
        guard let pb = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        let pts = CMSampleBufferGetPresentationTimeStamp(sampleBuffer)
        let rotation = orientationTracker.currentRotation()
        let isFront = activeDevice?.position == .front
        encoder?.encode(
            pixelBuffer: pb,
            pts: pts,
            rotation: rotation,
            isCameraMode: true,
            mirrorHorizontal: isFront && mirrorSelfie
        )
    }
}

/// Dedicated 4K/60fps PC Webcam engine using AVCaptureSession + VideoToolbox.
@MainActor
public final class CameraStudioController: ObservableObject {
    @Published public private(set) var isRunning = false
    @Published public private(set) var activeLens: WebcamLensOption = .wide
    @Published public private(set) var zoomFactor: Double = 1.0
    @Published public private(set) var maxZoomFactor: Double = 10.0
    @Published public private(set) var torchEnabled = false
    @Published public var mirrorSelfie = true {
        didSet { worker.setMirrorSelfie(mirrorSelfie) }
    }
    @Published public private(set) var exposureLocked = false
    @Published public private(set) var focusLocked = false
    @Published public private(set) var statusMessage = "4K Webcam ready"

    private let orientationTracker: DeviceOrientationTracker
    private let worker: CameraCaptureWorker
    private weak var lastEncoder: HardwareVideoEncoder?
    private var requestedFps = 60
    private var prefer4K = true

    public var captureSession: AVCaptureSession { worker.captureSession }

    public init() {
        let tracker = DeviceOrientationTracker()
        self.orientationTracker = tracker
        self.worker = CameraCaptureWorker(orientationTracker: tracker)
        self.worker.onStatusUpdate = { [weak self] running, maxZoom, message in
            Task { @MainActor [weak self] in
                self?.isRunning = running
                self?.maxZoomFactor = maxZoom
                self?.statusMessage = message
            }
        }
    }

    public func start(encoder: HardwareVideoEncoder, targetFps: Int = 60, prefer4K: Bool = true) {
        self.lastEncoder = encoder
        self.requestedFps = targetFps
        self.prefer4K = prefer4K
        worker.start(lens: activeLens, fps: targetFps, prefer4K: prefer4K, encoder: encoder, mirrorSelfie: mirrorSelfie)
    }

    public func stop() {
        worker.stop()
    }

    public func applyControlCommand(_ cmd: McstControlCommand) {
        if let lensStr = cmd.lens, let lens = WebcamLensOption(rawValue: lensStr) {
            selectLens(lens)
        }
        if let z = cmd.zoom { setZoom(z) }
        if let t = cmd.torch { setTorch(t) }
        if let m = cmd.mirrorSelfie { mirrorSelfie = m }
        if let exp = cmd.lockExposure { setExposureLock(exp) }
        if let foc = cmd.lockFocus { setFocusLock(foc) }
    }

    public func selectLens(_ lens: WebcamLensOption) {
        activeLens = lens
        guard isRunning, let enc = lastEncoder else { return }
        worker.start(lens: lens, fps: requestedFps, prefer4K: prefer4K, encoder: enc, mirrorSelfie: mirrorSelfie)
    }

    public func setZoom(_ zoom: Double) {
        zoomFactor = zoom
        worker.setZoom(zoom)
    }

    public func setTorch(_ enabled: Bool) {
        torchEnabled = enabled
        worker.setTorch(enabled)
    }

    public func setExposureLock(_ locked: Bool) {
        exposureLocked = locked
        worker.setExposureLock(locked)
    }

    public func setFocusLock(_ locked: Bool) {
        focusLocked = locked
        worker.setFocusLock(locked)
    }
}
