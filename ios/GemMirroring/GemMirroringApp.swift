import SwiftUI
import AVFoundation
import UIKit
import GemMirroringProtocol

@MainActor
final class AppController: ObservableObject {
    @Published var selectedTab = 0
    @Published var discoveredHosts: [DiscoveredPcHost] = []
    @Published var manualIp = UserDefaults.standard.string(forKey: "GemMirroring.ManualPcIp") ?? ""
    @Published var transportStatus = "Listening USB (:55555) • Waiting for Wi-Fi PC"
    @Published var activeTransport = "disconnected"
    @Published var showingQrScanner = false

    @Published var selectedCodec = "hevc"
    @Published var selectedResolution: VideoResolutionPreset = .native
    @Published var selectedFps = 60
    @Published var selectedBitrateMbps = 20

    let encoder = HardwareVideoEncoder()
    let transport = HybridTransportManager()
    let proAudio = ProAudioEngine()
    let screenEngine: ScreenCaptureEngine
    let cameraStudio = CameraStudioController()

    private var telemetryTimer: Timer?

    init() {
        self.screenEngine = ScreenCaptureEngine(encoder: encoder, transport: transport, proAudio: proAudio)

        encoder.onEncodedAccessUnit = { [weak transport] annexB, isHEVC, isKey, w, h, rot, isCam, mirrorH, tsMs in
            transport?.sendVideo(
                annexB: annexB,
                isHEVC: isHEVC,
                isKeyframe: isKey,
                width: w,
                height: h,
                rotation: rot,
                isCameraMode: isCam,
                mirrorHorizontal: mirrorH,
                timestampMs: tsMs
            )
        }

        proAudio.onMicPcmCaptured = { [weak transport] pcm, sr, ch in
            let tsMs = UInt64(DispatchTime.now().uptimeNanoseconds / 1_000_000)
            transport?.sendAudio(s16LePcm: pcm, sampleRate: sr, channels: ch, isAppAudio: false, timestampMs: tsMs)
        }

        transport.onTransportStatusChanged = { [weak self] mode, detail in
            Task { @MainActor [weak self] in
                self?.activeTransport = mode
                self?.transportStatus = detail
            }
        }
        transport.onDiscoveredHostsChanged = { [weak self] hosts in
            Task { @MainActor [weak self] in
                self?.discoveredHosts = hosts
            }
        }
        transport.onControlCommandReceived = { [weak self] cmd in
            Task { @MainActor [weak self] in
                self?.handleRemoteControl(cmd)
            }
        }

        transport.startServices()
        telemetryTimer = Timer.scheduledTimer(withTimeInterval: 1.5, repeats: true) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.publishTelemetry()
            }
        }
    }

    func applyVideoSettings() {
        let cfg = VideoEncoderConfig(
            codec: selectedCodec,
            resolution: selectedResolution,
            fps: selectedFps,
            bitrateMbps: selectedBitrateMbps
        )
        encoder.updateConfig(cfg)
    }

    func connectToPc(ip: String, port: UInt16 = 55556) {
        let trimmed = ip.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        UserDefaults.standard.set(trimmed, forKey: "GemMirroring.ManualPcIp")
        manualIp = trimmed
        transport.connectWifi(host: trimmed, port: port)
    }

    func handleQrCodePayload(_ text: String) {
        showingQrScanner = false
        guard let comps = URLComponents(string: text),
              comps.scheme == "gemmirror",
              let ip = comps.queryItems?.first(where: { $0.name == "ip" })?.value else {
            return
        }
        let port = comps.queryItems?.first(where: { $0.name == "port" }).flatMap { UInt16($0.value ?? "") } ?? 55556
        connectToPc(ip: ip, port: port)
    }

    private func handleRemoteControl(_ cmd: McstControlCommand) {
        switch cmd.command {
        case "request_keyframe":
            encoder.requestKeyframe()
        case "set_video_config":
            if let c = cmd.codec { selectedCodec = c }
            if let r = cmd.resolution, let preset = VideoResolutionPreset(rawValue: r) { selectedResolution = preset }
            if let f = cmd.fps { selectedFps = f }
            if let b = cmd.bitrateMbps { selectedBitrateMbps = b }
            applyVideoSettings()
        case "set_camera":
            if cmd.mode == "camera" {
                selectedTab = 1
                screenEngine.stopCapture()
                cameraStudio.start(encoder: encoder, targetFps: selectedFps, prefer4K: true)
            } else if cmd.mode == "screen" {
                selectedTab = 0
                cameraStudio.stop()
            }
            cameraStudio.applyControlCommand(cmd)
        case "set_audio":
            proAudio.applyControlCommand(cmd)
        default:
            break
        }
    }

    private func publishTelemetry() {
        let mode = cameraStudio.isRunning ? "camera" : (screenEngine.isCapturing ? "screen" : "idle")
        let device = UIDevice.current
        let report = McstTelemetryReport(
            deviceId: device.identifierForVendor?.uuidString ?? "ios-device",
            deviceName: device.name,
            model: device.model,
            iosVersion: device.systemVersion,
            mode: mode,
            transport: activeTransport,
            activeMic: proAudio.activeMicName,
            activePolarPattern: proAudio.activePolarPattern,
            preferredMicrophoneMode: proAudio.preferredMicrophoneModeLabel,
            activeMicrophoneMode: proAudio.voiceProcessingEnabled ? "voiceIsolation" : proAudio.preferredMicrophoneModeLabel,
            availableMics: proAudio.availableMics,
            width: Int(UIScreen.main.nativeBounds.width),
            height: Int(UIScreen.main.nativeBounds.height),
            captureFps: Double(selectedFps),
            bitrateMbps: Double(selectedBitrateMbps)
        )
        transport.sendTelemetry(report)
    }
}

@main
struct GemMirroringApp: App {
    @StateObject private var controller = AppController()

    var body: some Scene {
        WindowGroup {
            TabView(selection: $controller.selectedTab) {
                MirrorTabView(controller: controller)
                    .tabItem { Label("Mirror", systemImage: "airplayvideo") }
                    .tag(0)

                WebcamTabView(controller: controller)
                    .tabItem { Label("4K Webcam", systemImage: "video.fill") }
                    .tag(1)

                AudioAndNetworkTabView(controller: controller)
                    .tabItem { Label("Audio & PC", systemImage: "mic.fill") }
                    .tag(2)
            }
            .sheet(isPresented: $controller.showingQrScanner) {
                QrScannerView { payload in
                    controller.handleQrCodePayload(payload)
                }
            }
        }
    }
}

private struct MirrorTabView: View {
    @ObservedObject var controller: AppController
    @ObservedObject var screenEngine: ScreenCaptureEngine

    init(controller: AppController) {
        self.controller = controller
        self.screenEngine = controller.screenEngine
    }

    var body: some View {
        NavigationStack {
            Form {
                Section("Transport Status") {
                    Text(controller.transportStatus)
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }

                Section("Full-Display ScreenCaptureKit (iOS 27+)") {
                    Button {
                        controller.cameraStudio.stop()
                        controller.applyVideoSettings()
                        screenEngine.presentPickerAndStart()
                    } label: {
                        Label("Start Screen Mirroring", systemImage: "rectangle.inset.filled.and.person.filled")
                    }

                    if screenEngine.isCapturing {
                        Button(role: .destructive) {
                            screenEngine.stopCapture()
                        } label: {
                            Label("Stop Screen Mirroring", systemImage: "stop.circle")
                        }
                    }

                    Text(screenEngine.statusMessage)
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }

                Section("Video Encoder (VideoToolbox)") {
                    Picker("Codec", selection: $controller.selectedCodec) {
                        Text("HEVC (H.265)").tag("hevc")
                        Text("H.264").tag("h264")
                    }
                    Picker("Max Resolution", selection: $controller.selectedResolution) {
                        ForEach(VideoResolutionPreset.allCases, id: \.self) { preset in
                            Text(preset.rawValue.uppercased()).tag(preset)
                        }
                    }
                    Picker("Target FPS", selection: $controller.selectedFps) {
                        Text("30 FPS").tag(30)
                        Text("60 FPS").tag(60)
                        Text("120 FPS").tag(120)
                    }
                    Stepper("Bitrate: \(controller.selectedBitrateMbps) Mbps", value: $controller.selectedBitrateMbps, in: 2...50, step: 2)
                    Button("Apply Encoder Settings") {
                        controller.applyVideoSettings()
                    }
                }
            }
            .navigationTitle("Gem Mirroring")
        }
    }
}

private struct WebcamTabView: View {
    @ObservedObject var controller: AppController
    @ObservedObject var cam: CameraStudioController

    init(controller: AppController) {
        self.controller = controller
        self.cam = controller.cameraStudio
    }

    var body: some View {
        NavigationStack {
            VStack(spacing: 12) {
                CameraPreviewRepresentable(session: cam.captureSession)
                    .frame(height: 260)
                    .clipShape(RoundedRectangle(cornerRadius: 12))
                    .padding(.horizontal)

                Form {
                    Section("4K/60fps PC Webcam") {
                        if cam.isRunning {
                            Button(role: .destructive) {
                                cam.stop()
                                controller.proAudio.stopMicrophoneTap()
                            } label: {
                                Label("Stop 4K Webcam", systemImage: "stop.fill")
                            }
                        } else {
                            Button {
                                controller.screenEngine.stopCapture()
                                controller.applyVideoSettings()
                                try? controller.proAudio.startMicrophoneTap(enableVoiceProcessing: controller.proAudio.preferredMicrophoneModeLabel == "voiceIsolation")
                                cam.start(encoder: controller.encoder, targetFps: controller.selectedFps, prefer4K: true)
                            } label: {
                                Label("Start 4K Webcam", systemImage: "video.fill")
                            }
                        }
                        Text(cam.statusMessage).font(.footnote).foregroundStyle(.secondary)
                    }

                    Section("Lens & Optics") {
                        Picker("Lens", selection: Binding(
                            get: { cam.activeLens },
                            set: { cam.selectLens($0) }
                        )) {
                            ForEach(WebcamLensOption.allCases, id: \.self) { lens in
                                Text(lens.displayName).tag(lens)
                            }
                        }
                        Slider(value: Binding(
                            get: { cam.zoomFactor },
                            set: { cam.setZoom($0) }
                        ), in: 1.0...max(2.0, cam.maxZoomFactor)) {
                            Text("Zoom")
                        }
                        Toggle("Torch", isOn: Binding(get: { cam.torchEnabled }, set: { cam.setTorch($0) }))
                        Toggle("Mirror Selfie", isOn: Binding(get: { cam.mirrorSelfie }, set: { cam.mirrorSelfie = $0 }))
                        Toggle("Lock Exposure", isOn: Binding(get: { cam.exposureLocked }, set: { cam.setExposureLock($0) }))
                        Toggle("Lock Focus", isOn: Binding(get: { cam.focusLocked }, set: { cam.setFocusLock($0) }))
                    }
                }
            }
            .navigationTitle("4K PC Webcam")
        }
    }
}

private struct AudioAndNetworkTabView: View {
    @ObservedObject var controller: AppController
    @ObservedObject var audio: ProAudioEngine

    init(controller: AppController) {
        self.controller = controller
        self.audio = controller.proAudio
    }

    var body: some View {
        NavigationStack {
            Form {
                Section("Pro Audio: 3-Mic & Voice Isolation") {
                    Text("iOS Mic Mode: \(audio.preferredMicrophoneModeLabel)")
                        .font(.subheadline)
                    ForEach(audio.availableMics) { mic in
                        Button {
                            audio.selectMicrophone(named: mic.id, polarPattern: mic.polarPatterns.first)
                        } label: {
                            HStack {
                                Text(mic.name)
                                Spacer()
                                if mic.id == audio.activeMicName {
                                    Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
                                }
                            }
                        }
                    }
                    Button {
                        audio.openMicrophoneModeSystemPrompt()
                    } label: {
                        Label("Open Mic Mode Prompt on iPhone", systemImage: "waveform.and.mic")
                    }
                }

                Section("Wi-Fi & QR Pairing (UDP :55557 / TCP :55556)") {
                    TextField("Windows PC IPv4 Address", text: $controller.manualIp)
                        .keyboardType(.decimalPad)
                    Button("Connect over Wi-Fi") {
                        controller.connectToPc(ip: controller.manualIp)
                    }
                    Button {
                        controller.showingQrScanner = true
                    } label: {
                        Label("Scan Windows QR Code", systemImage: "qrcode.viewfinder")
                    }
                    ForEach(controller.discoveredHosts) { host in
                        Button("\(host.hostName) (\(host.ipv4))") {
                            controller.connectToPc(ip: host.ipv4, port: host.tcpPort)
                        }
                    }
                }
            }
            .navigationTitle("Audio & PC")
        }
    }
}

private struct CameraPreviewRepresentable: UIViewRepresentable {
    let session: AVCaptureSession

    func makeUIView(context: Context) -> PreviewUIView {
        let view = PreviewUIView()
        view.previewLayer.session = session
        view.previewLayer.videoGravity = .resizeAspectFill
        return view
    }

    func updateUIView(_ uiView: PreviewUIView, context: Context) {
        uiView.previewLayer.session = session
    }

    final class PreviewUIView: UIView {
        override class var layerClass: AnyClass { AVCaptureVideoPreviewLayer.self }
        var previewLayer: AVCaptureVideoPreviewLayer { layer as! AVCaptureVideoPreviewLayer }
    }
}

private struct QrScannerView: UIViewControllerRepresentable {
    let onDetected: (String) -> Void

    func makeUIViewController(context: Context) -> QrScannerController {
        let vc = QrScannerController()
        vc.onDetected = onDetected
        return vc
    }

    func updateUIViewController(_ uiViewController: QrScannerController, context: Context) {}

    final class QrScannerController: UIViewController, @preconcurrency AVCaptureMetadataOutputObjectsDelegate {
        private final class SessionBox: @unchecked Sendable {
            let session = AVCaptureSession()
        }
        var onDetected: ((String) -> Void)?
        private nonisolated let box = SessionBox()
        private nonisolated let qrQueue = DispatchQueue(label: "com.gemmirroring.qr")

        override func viewDidLoad() {
            super.viewDidLoad()
            let session = box.session
            guard let dev = AVCaptureDevice.default(for: .video),
                  let input = try? AVCaptureDeviceInput(device: dev),
                  session.canAddInput(input) else { return }
            session.addInput(input)
            let output = AVCaptureMetadataOutput()
            if session.canAddOutput(output) {
                session.addOutput(output)
                output.setMetadataObjectsDelegate(self, queue: .main)
                output.metadataObjectTypes = [.qr]
            }
            let preview = AVCaptureVideoPreviewLayer(session: session)
            preview.frame = view.bounds
            preview.videoGravity = .resizeAspectFill
            view.layer.addSublayer(preview)
            let holder = box
            qrQueue.async {
                holder.session.startRunning()
            }
        }

        nonisolated func metadataOutput(
            _ output: AVCaptureMetadataOutput,
            didOutput metadataObjects: [AVMetadataObject],
            from connection: AVCaptureConnection
        ) {
            guard let obj = metadataObjects.first as? AVMetadataMachineReadableCodeObject,
                  let str = obj.stringValue else { return }
            let holder = box
            qrQueue.async {
                holder.session.stopRunning()
            }
            Task { @MainActor [weak self] in
                self?.onDetected?(str)
            }
        }
    }
}
