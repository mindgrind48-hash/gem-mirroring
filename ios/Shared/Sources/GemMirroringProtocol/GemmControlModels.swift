import Foundation

public enum GemmStreamMode: String, Codable, Sendable {
    case screenMirroring = "screen_mirroring"
    case phoneCameraStudio = "phone_camera_studio"
}

public enum GemmVideoCodec: String, Codable, Sendable {
    case h264
    case hevc
}

public enum GemmQualityPreset: String, Codable, Sendable {
    case auto
    case lowLatency = "low_latency"
    case balanced
    case highQuality = "high_quality"
}

public enum GemmTransportType: String, Codable, Sendable {
    case usbTcp = "usb_tcp"
    case wifiTcp = "wifi_tcp"
    case wifiUdp = "wifi_udp"
    case switching
}

public struct GemmCameraFormat: Codable, Equatable, Sendable {
    public let width: Int
    public let height: Int
    public let maxFps: Double

    public init(width: Int, height: Int, maxFps: Double) {
        self.width = width
        self.height = height
        self.maxFps = maxFps
    }
}

public struct GemmCameraCapability: Codable, Equatable, Sendable {
    public let id: String
    public let position: String
    public let lens: String
    public let formats: [GemmCameraFormat]

    public init(id: String, position: String, lens: String, formats: [GemmCameraFormat]) {
        self.id = id
        self.position = position
        self.lens = lens
        self.formats = formats
    }
}

public struct GemmStreamConfiguration: Codable, Equatable, Sendable {
    public let mode: GemmStreamMode
    public let codec: GemmVideoCodec
    public let targetWidth: Int
    public let targetHeight: Int
    public let targetFps: Int
    public let targetBitrateBps: Int
    public let qualityPreset: GemmQualityPreset

    public init(
        mode: GemmStreamMode,
        codec: GemmVideoCodec,
        targetWidth: Int,
        targetHeight: Int,
        targetFps: Int,
        targetBitrateBps: Int,
        qualityPreset: GemmQualityPreset
    ) {
        self.mode = mode
        self.codec = codec
        self.targetWidth = targetWidth
        self.targetHeight = targetHeight
        self.targetFps = targetFps
        self.targetBitrateBps = targetBitrateBps
        self.qualityPreset = qualityPreset
    }
}

public struct GemmControlEnvelope<Payload: Codable & Sendable>: Codable, Sendable {
    public let protocolVersion: String
    public let messageId: String
    public let sessionId: String?
    public let type: String
    public let timestampMicros: UInt64
    public let payload: Payload

    public init(
        protocolVersion: String = "1.0",
        messageId: String,
        sessionId: String? = nil,
        type: String,
        timestampMicros: UInt64,
        payload: Payload
    ) {
        self.protocolVersion = protocolVersion
        self.messageId = messageId
        self.sessionId = sessionId
        self.type = type
        self.timestampMicros = timestampMicros
        self.payload = payload
    }
}
