import Foundation
import ImageIO

public enum McstPacketType: UInt8, Sendable, Equatable {
    case h264 = 1
    case hevc = 2
    case pcmAudio = 3
    case telemetryJson = 4
    case controlJson = 5
    case heartbeat = 6
}

public enum McstRotation: UInt8, Sendable, Equatable {
    case deg0 = 0
    case deg90Cw = 1
    case deg180 = 2
    case deg90Ccw = 3

    /// Authoritative mapping from Apple CGImagePropertyOrientation:
    /// .up -> 0°, .right -> 90° CW, .down -> 180°, .left -> 90° CCW (270° CW).
    public static func from(cgOrientation: CGImagePropertyOrientation) -> (rotation: McstRotation, mirrored: Bool) {
        switch cgOrientation {
        case .up: return (.deg0, false)
        case .upMirrored: return (.deg0, true)
        case .down: return (.deg180, false)
        case .downMirrored: return (.deg180, true)
        case .right: return (.deg90Cw, false)
        case .rightMirrored: return (.deg90Cw, true)
        case .left: return (.deg90Ccw, false)
        case .leftMirrored: return (.deg90Ccw, true)
        @unknown default: return (.deg0, false)
        }
    }
}

public struct McstPacketFlags: OptionSet, Sendable, Equatable {
    public let rawValue: UInt16

    public init(rawValue: UInt16) {
        self.rawValue = rawValue
    }

    public static let keyframe = McstPacketFlags(rawValue: 1 << 2)
    public static let cameraMode = McstPacketFlags(rawValue: 1 << 3)
    public static let mirrorHorizontal = McstPacketFlags(rawValue: 1 << 4)
    public static let appAudio = McstPacketFlags(rawValue: 1 << 5)

    public var rotation: McstRotation {
        McstRotation(rawValue: UInt8(rawValue & 0x0003)) ?? .deg0
    }

    public func withRotation(_ rotation: McstRotation) -> McstPacketFlags {
        McstPacketFlags(rawValue: (rawValue & ~0x0003) | UInt16(rotation.rawValue & 0x03))
    }
}

public enum McstPacketError: Error, Equatable, Sendable {
    case truncatedHeader(actualBytes: Int)
    case invalidMagic(UInt32)
    case unsupportedVersion(UInt8)
    case unknownPacketType(UInt8)
    case payloadTooLarge(actual: UInt32, maxAllowed: UInt32)
    case invalidAudioSubheader
}

/// 24-byte big-endian MCST v2 packet header (!4sBBHHHIQ).
public struct McstPacketHeader: Equatable, Sendable {
    public static let magic: UInt32 = 0x4D435354 // "MCST"
    public static let currentVersion: UInt8 = 2
    public static let byteSize: Int = 24
    public static let maxControlPayloadBytes: UInt32 = 256 * 1024
    public static let maxMediaPayloadBytes: UInt32 = 16 * 1024 * 1024

    public let version: UInt8
    public let packetType: McstPacketType
    public let flags: McstPacketFlags
    public let width: UInt16
    public let height: UInt16
    public let payloadLength: UInt32
    public let timestampMs: UInt64

    public init(
        version: UInt8 = McstPacketHeader.currentVersion,
        packetType: McstPacketType,
        flags: McstPacketFlags = [],
        width: UInt16 = 0,
        height: UInt16 = 0,
        payloadLength: UInt32,
        timestampMs: UInt64
    ) {
        self.version = version
        self.packetType = packetType
        self.flags = flags
        self.width = width
        self.height = height
        self.payloadLength = payloadLength
        self.timestampMs = timestampMs
    }

    public func encode() throws -> Data {
        guard version == Self.currentVersion else {
            throw McstPacketError.unsupportedVersion(version)
        }
        try validatePayloadLimit()
        var data = Data(capacity: Self.byteSize)
        appendBigEndian(Self.magic, to: &data)
        data.append(version)
        data.append(packetType.rawValue)
        appendBigEndian(flags.rawValue, to: &data)
        appendBigEndian(width, to: &data)
        appendBigEndian(height, to: &data)
        appendBigEndian(payloadLength, to: &data)
        appendBigEndian(timestampMs, to: &data)
        return data
    }

    public static func encodePacket(
        packetType: McstPacketType,
        flags: McstPacketFlags = [],
        width: UInt16 = 0,
        height: UInt16 = 0,
        payload: Data,
        timestampMs: UInt64
    ) throws -> Data {
        let header = McstPacketHeader(
            packetType: packetType,
            flags: flags,
            width: width,
            height: height,
            payloadLength: UInt32(payload.count),
            timestampMs: timestampMs
        )
        var out = try header.encode()
        out.append(payload)
        return out
    }

    public static func decode(from data: Data) throws -> McstPacketHeader {
        guard data.count >= byteSize else {
            throw McstPacketError.truncatedHeader(actualBytes: data.count)
        }
        let s = data.startIndex
        let parsedMagic = readUInt32(data, at: s)
        guard parsedMagic == magic else {
            throw McstPacketError.invalidMagic(parsedMagic)
        }
        let version = data[s + 4]
        guard version == currentVersion else {
            throw McstPacketError.unsupportedVersion(version)
        }
        let rawType = data[s + 5]
        guard let packetType = McstPacketType(rawValue: rawType) else {
            throw McstPacketError.unknownPacketType(rawType)
        }
        let rawFlags = readUInt16(data, at: s + 6)
        let width = readUInt16(data, at: s + 8)
        let height = readUInt16(data, at: s + 10)
        let payloadLen = readUInt32(data, at: s + 12)
        let timestampMs = readUInt64(data, at: s + 16)

        let hdr = McstPacketHeader(
            version: version,
            packetType: packetType,
            flags: McstPacketFlags(rawValue: rawFlags),
            width: width,
            height: height,
            payloadLength: payloadLen,
            timestampMs: timestampMs
        )
        try hdr.validatePayloadLimit()
        return hdr
    }

    private func validatePayloadLimit() throws {
        let limit = (packetType == .controlJson || packetType == .telemetryJson)
            ? Self.maxControlPayloadBytes
            : Self.maxMediaPayloadBytes
        if payloadLength > limit {
            throw McstPacketError.payloadTooLarge(actual: payloadLength, maxAllowed: limit)
        }
    }

    private func appendBigEndian<T: FixedWidthInteger>(_ value: T, to data: inout Data) {
        var be = value.bigEndian
        withUnsafeBytes(of: &be) { data.append(contentsOf: $0) }
    }

    private static func readUInt16(_ d: Data, at i: Int) -> UInt16 {
        (UInt16(d[i]) << 8) | UInt16(d[i + 1])
    }

    private static func readUInt32(_ d: Data, at i: Int) -> UInt32 {
        (UInt32(d[i]) << 24) | (UInt32(d[i + 1]) << 16) | (UInt32(d[i + 2]) << 8) | UInt32(d[i + 3])
    }

    private static func readUInt64(_ d: Data, at i: Int) -> UInt64 {
        (UInt64(readUInt32(d, at: i)) << 32) | UInt64(readUInt32(d, at: i + 4))
    }
}

/// 8-byte big-endian PCM subheader (!IHH): sample_rate, channels, bit_depth=16.
public struct McstAudioSubheader: Equatable, Sendable {
    public static let byteSize: Int = 8
    public static let requiredBitDepth: UInt16 = 16

    public let sampleRate: UInt32
    public let channels: UInt16
    public let bitDepth: UInt16

    public init(sampleRate: UInt32, channels: UInt16, bitDepth: UInt16 = 16) {
        self.sampleRate = sampleRate
        self.channels = channels
        self.bitDepth = bitDepth
    }

    public func encode() throws -> Data {
        guard sampleRate >= 8000, sampleRate <= 192_000, channels == 1 || channels == 2, bitDepth == 16 else {
            throw McstPacketError.invalidAudioSubheader
        }
        var data = Data(capacity: Self.byteSize)
        var sr = sampleRate.bigEndian
        var ch = channels.bigEndian
        var bd = bitDepth.bigEndian
        withUnsafeBytes(of: &sr) { data.append(contentsOf: $0) }
        withUnsafeBytes(of: &ch) { data.append(contentsOf: $0) }
        withUnsafeBytes(of: &bd) { data.append(contentsOf: $0) }
        return data
    }

    public static func decode(from data: Data) throws -> McstAudioSubheader {
        guard data.count >= byteSize else {
            throw McstPacketError.invalidAudioSubheader
        }
        let s = data.startIndex
        let sr = (UInt32(data[s]) << 24) | (UInt32(data[s + 1]) << 16) | (UInt32(data[s + 2]) << 8) | UInt32(data[s + 3])
        let ch = (UInt16(data[s + 4]) << 8) | UInt16(data[s + 5])
        let bd = (UInt16(data[s + 6]) << 8) | UInt16(data[s + 7])
        guard sr >= 8000, sr <= 192_000, ch == 1 || ch == 2, bd == 16 else {
            throw McstPacketError.invalidAudioSubheader
        }
        return McstAudioSubheader(sampleRate: sr, channels: ch, bitDepth: bd)
    }
}

public enum PcmInputLayout: Sendable {
    case int16LittleEndianInterleaved
    case int16BigEndianInterleaved
    case float32Interleaved
    case float32Planar
}

public enum PcmAudioNormalizer {
    public static func normalizeToS16LE(data: Data, layout: PcmInputLayout, channels: Int) -> Data {
        guard channels == 1 || channels == 2, !data.isEmpty else { return Data() }

        switch layout {
        case .int16LittleEndianInterleaved:
            return data

        case .int16BigEndianInterleaved:
            guard data.count % (channels * 2) == 0 else { return Data() }
            var out = Data(count: data.count)
            data.withUnsafeBytes { src in
                out.withUnsafeMutableBytes { dst in
                    guard let s = src.baseAddress?.assumingMemoryBound(to: UInt8.self),
                          let d = dst.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return }
                    for i in stride(from: 0, to: data.count, by: 2) {
                        d[i] = s[i + 1]
                        d[i + 1] = s[i]
                    }
                }
            }
            return out

        case .float32Interleaved:
            guard data.count % (channels * 4) == 0 else { return Data() }
            let count = data.count / 4
            var out = Data(count: count * 2)
            data.withUnsafeBytes { src in
                out.withUnsafeMutableBytes { dst in
                    guard let s = src.baseAddress?.assumingMemoryBound(to: Float.self),
                          let d = dst.baseAddress?.assumingMemoryBound(to: Int16.self) else { return }
                    for i in 0..<count {
                        d[i] = floatToInt16(s[i])
                    }
                }
            }
            return out

        case .float32Planar:
            guard data.count % (channels * 4) == 0 else { return Data() }
            let frames = data.count / (channels * 4)
            var out = Data(count: frames * channels * 2)
            data.withUnsafeBytes { src in
                out.withUnsafeMutableBytes { dst in
                    guard let s = src.baseAddress?.assumingMemoryBound(to: Float.self),
                          let d = dst.baseAddress?.assumingMemoryBound(to: Int16.self) else { return }
                    for frame in 0..<frames {
                        for ch in 0..<channels {
                            d[frame * channels + ch] = floatToInt16(s[ch * frames + frame])
                        }
                    }
                }
            }
            return out
        }
    }

    private static func floatToInt16(_ value: Float) -> Int16 {
        if value.isNaN { return 0 }
        let clamped = max(-1.0, min(1.0, value))
        let scaled = clamped < 0 ? Double(clamped) * 32768.0 : Double(clamped) * 32767.0
        return Int16(max(Double(Int16.min), min(Double(Int16.max), scaled.rounded())))
    }
}

public final class McstStreamFramer: @unchecked Sendable {
    private var buffer = Data()

    public init() {}

    public func feed(_ chunk: Data) {
        if !chunk.isEmpty {
            buffer.append(chunk)
        }
    }

    public func nextPacket() throws -> (header: McstPacketHeader, payload: Data)? {
        guard buffer.count >= McstPacketHeader.byteSize else { return nil }
        let header = try McstPacketHeader.decode(from: buffer.prefix(McstPacketHeader.byteSize))
        let total = McstPacketHeader.byteSize + Int(header.payloadLength)
        guard buffer.count >= total else { return nil }
        let start = buffer.startIndex
        let payload = Data(buffer[start + McstPacketHeader.byteSize ..< start + total])
        buffer.removeFirst(total)
        return (header, payload)
    }
}
