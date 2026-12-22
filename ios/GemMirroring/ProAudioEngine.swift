import Foundation
import AVFoundation
import Combine
import UIKit
import GemMirroringProtocol

@MainActor
public final class ProAudioEngine: NSObject, ObservableObject {
    @Published public private(set) var availableMics: [McstMicInfo] = []
    @Published public private(set) var activeMicName: String = "Bottom"
    @Published public private(set) var activePolarPattern: String? = "Omnidirectional"
    @Published public private(set) var preferredMicrophoneModeLabel: String = "standard"
    @Published public private(set) var appAudioEnabled: Bool = true
    @Published public private(set) var micEnabled: Bool = true
    @Published public private(set) var voiceProcessingEnabled: Bool = false

    private var audioEngine: AVAudioEngine?
    private var routeObserver: NSObjectProtocol?
    private var activeObserver: NSObjectProtocol?

    public nonisolated(unsafe) var onMicPcmCaptured: (@Sendable (_ s16LePcm: Data, _ sampleRate: UInt32, _ channels: UInt16) -> Void)?

    public override init() {
        super.init()
        refreshAvailableMics()
        observeSystemChanges()
    }

    deinit {
        if let routeObserver { NotificationCenter.default.removeObserver(routeObserver) }
        if let activeObserver { NotificationCenter.default.removeObserver(activeObserver) }
    }

    public func activateSessionForCapture() throws {
        let session = AVAudioSession.sharedInstance()
        try session.setCategory(
            .playAndRecord,
            mode: .default,
            options: [.defaultToSpeaker, .allowBluetoothHFP, .mixWithOthers]
        )
        try session.setActive(true)
        refreshAvailableMics()
    }

    public func refreshAvailableMics() {
        let session = AVAudioSession.sharedInstance()
        var list: [McstMicInfo] = []

        if let inputs = session.availableInputs {
            for port in inputs {
                if port.portType == .builtInMic, let sources = port.dataSources, !sources.isEmpty {
                    for src in sources {
                        let patterns = (src.supportedPolarPatterns ?? []).map { $0.rawValue }
                        list.append(McstMicInfo(id: src.dataSourceName, name: src.dataSourceName, polarPatterns: patterns))
                    }
                } else {
                    list.append(McstMicInfo(id: port.portName, name: port.portName, polarPatterns: []))
                }
            }
        }

        if list.isEmpty {
            list = [McstMicInfo(id: "Bottom", name: "Bottom", polarPatterns: ["Omnidirectional"])]
        }
        availableMics = list

        if let currentRouteMic = session.currentRoute.inputs.first {
            if let preferredSrc = currentRouteMic.preferredDataSource {
                activeMicName = preferredSrc.dataSourceName
                activePolarPattern = preferredSrc.selectedPolarPattern?.rawValue
            } else {
                activeMicName = currentRouteMic.portName
            }
        }
        preferredMicrophoneModeLabel = Self.label(for: AVCaptureDevice.preferredMicrophoneMode)
    }

    public func selectMicrophone(named sourceName: String, polarPattern: String? = nil) {
        let session = AVAudioSession.sharedInstance()
        guard let inputs = session.availableInputs else { return }

        for port in inputs {
            if port.portType == .builtInMic, let sources = port.dataSources {
                if let match = sources.first(where: { $0.dataSourceName.caseInsensitiveCompare(sourceName) == .orderedSame }) {
                    try? session.setPreferredInput(port)
                    if let polarPattern,
                       let pattern = match.supportedPolarPatterns?.first(where: { $0.rawValue.caseInsensitiveCompare(polarPattern) == .orderedSame }) {
                        try? match.setPreferredPolarPattern(pattern)
                    }
                    try? port.setPreferredDataSource(match)
                    activeMicName = match.dataSourceName
                    activePolarPattern = match.selectedPolarPattern?.rawValue ?? polarPattern
                    return
                }
            } else if port.portName.caseInsensitiveCompare(sourceName) == .orderedSame {
                try? session.setPreferredInput(port)
                activeMicName = port.portName
                activePolarPattern = nil
                return
            }
        }
    }

    /// Opens iOS's official system Microphone Mode picker so the user can confirm Voice Isolation.
    public func openMicrophoneModeSystemPrompt() {
        AVCaptureDevice.showSystemUserInterface(.microphoneModes)
        preferredMicrophoneModeLabel = Self.label(for: AVCaptureDevice.preferredMicrophoneMode)
    }

    public func startMicrophoneTap(enableVoiceProcessing: Bool) throws {
        stopMicrophoneTap()
        try activateSessionForCapture()

        let engine = AVAudioEngine()
        let input = engine.inputNode
        if enableVoiceProcessing {
            try? input.setVoiceProcessingEnabled(true)
        }
        voiceProcessingEnabled = input.isVoiceProcessingEnabled

        let hwFormat = input.outputFormat(forBus: 0)
        let channels = max(1, min(2, Int(hwFormat.channelCount)))
        let sampleRate = UInt32(max(8000, min(192_000, Int(hwFormat.sampleRate.rounded()))))
        let callback = onMicPcmCaptured

        input.installTap(onBus: 0, bufferSize: 1024, format: hwFormat) { buffer, _ in
            guard let callback,
                  let s16 = Self.extractNormalizedS16LE(from: buffer, channels: channels) else { return }
            callback(s16, sampleRate, UInt16(channels))
        }

        engine.prepare()
        try engine.start()
        audioEngine = engine
    }

    public func stopMicrophoneTap() {
        if let engine = audioEngine {
            engine.inputNode.removeTap(onBus: 0)
            engine.stop()
            audioEngine = nil
        }
    }

    public func applyControlCommand(_ cmd: McstControlCommand) {
        if let appEnabled = cmd.appAudioEnabled {
            appAudioEnabled = appEnabled
        }
        if let mic = cmd.micEnabled {
            micEnabled = mic
        }
        if let micSource = cmd.micSource {
            selectMicrophone(named: micSource, polarPattern: cmd.polarPattern)
        }
        if cmd.promptVoiceIsolation == true {
            try? audioEngine?.inputNode.setVoiceProcessingEnabled(true)
            voiceProcessingEnabled = audioEngine?.inputNode.isVoiceProcessingEnabled ?? voiceProcessingEnabled
            openMicrophoneModeSystemPrompt()
        }
    }

    private func observeSystemChanges() {
        routeObserver = NotificationCenter.default.addObserver(
            forName: AVAudioSession.routeChangeNotification,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.refreshAvailableMics()
            }
        }
        activeObserver = NotificationCenter.default.addObserver(
            forName: UIApplication.didBecomeActiveNotification,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.refreshAvailableMics()
            }
        }
    }

    private static func label(for mode: AVCaptureDevice.MicrophoneMode) -> String {
        switch mode {
        case .standard: return "standard"
        case .wideSpectrum: return "wideSpectrum"
        case .voiceIsolation: return "voiceIsolation"
        @unknown default: return "unknown"
        }
    }

    private nonisolated static func extractNormalizedS16LE(from buffer: AVAudioPCMBuffer, channels: Int) -> Data? {
        let frames = Int(buffer.frameLength)
        guard frames > 0 else { return nil }

        if let floatChannels = buffer.floatChannelData {
            if buffer.format.isInterleaved {
                let ptr = floatChannels[0]
                let data = Data(bytes: ptr, count: frames * channels * MemoryLayout<Float>.size)
                return PcmAudioNormalizer.normalizeToS16LE(data: data, layout: .float32Interleaved, channels: channels)
            } else {
                var planar = Data(capacity: frames * channels * MemoryLayout<Float>.size)
                for ch in 0..<channels {
                    planar.append(Data(bytes: floatChannels[ch], count: frames * MemoryLayout<Float>.size))
                }
                return PcmAudioNormalizer.normalizeToS16LE(data: planar, layout: .float32Planar, channels: channels)
            }
        }

        if let int16Channels = buffer.int16ChannelData {
            let isBigEndian = (buffer.format.streamDescription.pointee.mFormatFlags & kAudioFormatFlagIsBigEndian) != 0
            if buffer.format.isInterleaved {
                let data = Data(bytes: int16Channels[0], count: frames * channels * 2)
                return PcmAudioNormalizer.normalizeToS16LE(
                    data: data,
                    layout: isBigEndian ? .int16BigEndianInterleaved : .int16LittleEndianInterleaved,
                    channels: channels
                )
            } else {
                var interleaved = Data(count: frames * channels * 2)
                interleaved.withUnsafeMutableBytes { dst in
                    guard let out = dst.baseAddress?.assumingMemoryBound(to: Int16.self) else { return }
                    for f in 0..<frames {
                        for ch in 0..<channels {
                            let raw = int16Channels[ch][f]
                            out[f * channels + ch] = isBigEndian ? Int16(bigEndian: raw) : raw
                        }
                    }
                }
                return interleaved
            }
        }

        return nil
    }
}
