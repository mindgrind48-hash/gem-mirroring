import Foundation

public struct McstMicInfo: Codable, Equatable, Identifiable, Sendable {
    public let id: String
    public let name: String
    public let polarPatterns: [String]

    enum CodingKeys: String, CodingKey {
        case id, name
        case polarPatterns = "polar_patterns"
    }

    public init(id: String, name: String, polarPatterns: [String]) {
        self.id = id
        self.name = name
        self.polarPatterns = polarPatterns
    }
}

public struct McstTelemetryReport: Codable, Equatable, Sendable {
    public let deviceId: String
    public let deviceName: String
    public let model: String
    public let iosVersion: String
    public let mode: String
    public let transport: String
    public let activeMic: String
    public let activePolarPattern: String?
    public let preferredMicrophoneMode: String
    public let activeMicrophoneMode: String?
    public let availableMics: [McstMicInfo]?
    public let width: Int
    public let height: Int
    public let captureFps: Double
    public let bitrateMbps: Double

    enum CodingKeys: String, CodingKey {
        case deviceId = "device_id"
        case deviceName = "device_name"
        case model
        case iosVersion = "ios_version"
        case mode, transport
        case activeMic = "active_mic"
        case activePolarPattern = "active_polar_pattern"
        case preferredMicrophoneMode = "preferred_microphone_mode"
        case activeMicrophoneMode = "active_microphone_mode"
        case availableMics = "available_mics"
        case width, height
        case captureFps = "capture_fps"
        case bitrateMbps = "bitrate_mbps"
    }

    public init(
        deviceId: String,
        deviceName: String,
        model: String,
        iosVersion: String,
        mode: String,
        transport: String,
        activeMic: String,
        activePolarPattern: String?,
        preferredMicrophoneMode: String,
        activeMicrophoneMode: String?,
        availableMics: [McstMicInfo]?,
        width: Int,
        height: Int,
        captureFps: Double,
        bitrateMbps: Double
    ) {
        self.deviceId = deviceId
        self.deviceName = deviceName
        self.model = model
        self.iosVersion = iosVersion
        self.mode = mode
        self.transport = transport
        self.activeMic = activeMic
        self.activePolarPattern = activePolarPattern
        self.preferredMicrophoneMode = preferredMicrophoneMode
        self.activeMicrophoneMode = activeMicrophoneMode
        self.availableMics = availableMics
        self.width = width
        self.height = height
        self.captureFps = captureFps
        self.bitrateMbps = bitrateMbps
    }
}

public struct McstControlCommand: Codable, Equatable, Sendable {
    public let command: String
    public let codec: String?
    public let resolution: String?
    public let fps: Int?
    public let bitrateMbps: Int?
    public let mode: String?
    public let lens: String?
    public let zoom: Double?
    public let torch: Bool?
    public let mirrorSelfie: Bool?
    public let lockExposure: Bool?
    public let lockFocus: Bool?
    public let micSource: String?
    public let polarPattern: String?
    public let appAudioEnabled: Bool?
    public let micEnabled: Bool?
    public let promptVoiceIsolation: Bool?

    enum CodingKeys: String, CodingKey {
        case command, codec, resolution, fps, mode, lens, zoom, torch
        case bitrateMbps = "bitrate_mbps"
        case mirrorSelfie = "mirror_selfie"
        case lockExposure = "lock_exposure"
        case lockFocus = "lock_focus"
        case micSource = "mic_source"
        case polarPattern = "polar_pattern"
        case appAudioEnabled = "app_audio_enabled"
        case micEnabled = "mic_enabled"
        case promptVoiceIsolation = "prompt_voice_isolation"
    }
}
