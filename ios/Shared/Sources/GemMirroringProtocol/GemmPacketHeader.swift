import Foundation

public enum GemmMessageType: UInt8, Sendable, Equatable {
    case controlJson = 0x01
    case videoFrame = 0x02
    case audioApp = 0x03
    case audioMic = 0x04
    case heartbeatPing = 0x05
    case heartbeatPong = 0x06
    case transportProbe = 0x07
}

public struct GemmPacketFlags: OptionSet, Sendable, Equatable {
    public let rawValue: UInt16

    public init(rawValue: UInt16) {
        self.rawValue = rawValue
    }

    public static let keyframe = GemmPacketFlags(rawValue: 1 << 0)
    public static let codecConfig = GemmPacketFlags(rawValue: 1 << 1)
    public static let fragmented = GemmPacketFlags(rawValue: 1 << 2)
    public static let lastFragment = GemmPacketFlags(rawValue: 1 << 3)
    public static let discontinuity = GemmPacketFlags(rawValue: 1 << 4)
    public static let audioFormatChanged = GemmPacketFlags(rawValue: 1 << 5)
}

public enum GemmPacketError: Error, Equatable, Sendable {
    case truncatedHeader(actualBytes: Int)
    case invalidMagic(UInt32)
    case unsupportedVersion(UInt8)
    case unknownMessageType(UInt8)
    case payloadTooLarge(actual: UInt32, maxAllowed: UInt32)
}

public struct GemmPacketHeader: Equatable, Sendable {
    public static let magic: UInt32 = 0x47454D4D // "GEMM"
    public static let currentVersion: UInt8 = 1
    public static let byteSize: Int = 28
    public static let maxControlPayloadBytes: UInt32 = 65_536
    public static let maxMediaPayloadBytes: UInt32 = 4_194_304

    public let version: UInt8
    public let messageType: GemmMessageType
    public let flags: GemmPacketFlags
    public let streamId: UInt32
    public let sequenceNumber: UInt32
    public let ptsMicros: UInt64
    public let payloadLength: UInt32

    public init(
        version: UInt8 = GemmPacketHeader.currentVersion,
        messageType: GemmMessageType,
        flags: GemmPacketFlags = [],
        streamId: UInt32,
        sequenceNumber: UInt32,
        ptsMicros: UInt64,
        payloadLength: UInt32
    ) {
        self.version = version
        self.messageType = messageType
        self.flags = flags
        self.streamId = streamId
        self.sequenceNumber = sequenceNumber
        self.ptsMicros = ptsMicros
        self.payloadLength = payloadLength
    }

    public func encode() throws -> Data {
        try validatePayloadLimit()
        var data = Data(capacity: Self.byteSize)
        appendBigEndian(Self.magic, to: &data)
        data.append(version)
        data.append(messageType.rawValue)
        appendBigEndian(flags.rawValue, to: &data)
        appendBigEndian(streamId, to: &data)
        appendBigEndian(sequenceNumber, to: &data)
        appendBigEndian(ptsMicros, to: &data)
        appendBigEndian(payloadLength, to: &data)
        return data
    }

    public static func decode(from data: Data) throws -> GemmPacketHeader {
        guard data.count >= byteSize else {
            throw GemmPacketError.truncatedHeader(actualBytes: data.count)
        }

        let start = data.startIndex
        let parsedMagic = readUInt32BigEndian(data, at: start)
        guard parsedMagic == magic else {
            throw GemmPacketError.invalidMagic(parsedMagic)
        }

        let version = data[start + 4]
        guard version == currentVersion else {
            throw GemmPacketError.unsupportedVersion(version)
        }

        let rawType = data[start + 5]
        guard let messageType = GemmMessageType(rawValue: rawType) else {
            throw GemmPacketError.unknownMessageType(rawType)
        }

        let rawFlags = readUInt16BigEndian(data, at: start + 6)
        let streamId = readUInt32BigEndian(data, at: start + 8)
        let sequenceNumber = readUInt32BigEndian(data, at: start + 12)
        let ptsMicros = readUInt64BigEndian(data, at: start + 16)
        let payloadLength = readUInt32BigEndian(data, at: start + 24)

        let header = GemmPacketHeader(
            version: version,
            messageType: messageType,
            flags: GemmPacketFlags(rawValue: rawFlags),
            streamId: streamId,
            sequenceNumber: sequenceNumber,
            ptsMicros: ptsMicros,
            payloadLength: payloadLength
        )
        try header.validatePayloadLimit()
        return header
    }

    private func validatePayloadLimit() throws {
        let limit = (messageType == .controlJson) ? Self.maxControlPayloadBytes : Self.maxMediaPayloadBytes
        if payloadLength > limit {
            throw GemmPacketError.payloadTooLarge(actual: payloadLength, maxAllowed: limit)
        }
    }

    private func appendBigEndian<T: FixedWidthInteger>(_ value: T, to data: inout Data) {
        var bigEndian = value.bigEndian
        withUnsafeBytes(of: &bigEndian) { data.append(contentsOf: $0) }
    }

    private static func readUInt16BigEndian(_ data: Data, at offset: Int) -> UInt16 {
        (UInt16(data[offset]) << 8) | UInt16(data[offset + 1])
    }

    private static func readUInt32BigEndian(_ data: Data, at offset: Int) -> UInt32 {
        (UInt32(data[offset]) << 24)
            | (UInt32(data[offset + 1]) << 16)
            | (UInt32(data[offset + 2]) << 8)
            | UInt32(data[offset + 3])
    }

    private static func readUInt64BigEndian(_ data: Data, at offset: Int) -> UInt64 {
        let high = UInt64(readUInt32BigEndian(data, at: offset))
        let low = UInt64(readUInt32BigEndian(data, at: offset + 4))
        return (high << 32) | low
    }
}
