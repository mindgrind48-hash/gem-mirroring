import Foundation

// Swift implementation of the screen-share protocol v1 (see docs/03-protocol-draft.md).
enum MsgType: UInt8 {
    case hello = 0x01, helloAck = 0x02
    case videoConfig = 0x10, videoFrame = 0x11
    case audioConfig = 0x20, audioFrame = 0x21
    case ping = 0x30, pong = 0x31
    case requestKeyframe = 0x50
    case bye = 0x7F
}

struct ByteWriter {
    var data = Data()
    mutating func u8(_ v: UInt8) { data.append(v) }
    mutating func u16(_ v: UInt16) { u8(UInt8(v >> 8)); u8(UInt8(v & 0xFF)) }
    mutating func u32(_ v: UInt32) { u16(UInt16(v >> 16)); u16(UInt16(v & 0xFFFF)) }
    mutating func u64(_ v: UInt64) { u32(UInt32(v >> 32)); u32(UInt32(v & 0xFFFF_FFFF)) }
    mutating func bytes(_ d: Data) { data.append(d) }
}

struct ByteReader {
    let data: Data
    var o = 0
    var ok = true
    init(_ d: Data) { data = d }
    mutating func u8() -> UInt8 {
        guard o + 1 <= data.count else { ok = false; return 0 }
        let v = data[data.startIndex + o]; o += 1; return v
    }
    mutating func u16() -> UInt16 { let h = UInt16(u8()); return (h << 8) | UInt16(u8()) }
    mutating func u32() -> UInt32 { let h = UInt32(u16()); return (h << 16) | UInt32(u16()) }
    mutating func u64() -> UInt64 { let h = UInt64(u32()); return (h << 32) | UInt64(u32()) }
}

func encodeFrame(type: MsgType, seq: UInt32, payload: Data) -> Data {
    var w = ByteWriter()
    w.u16(0x5353); w.u8(1); w.u8(type.rawValue)
    w.u32(UInt32(payload.count)); w.u32(seq); w.u32(0)
    w.bytes(payload)
    return w.data
}

/// Incremental parser. Returns nil from `next()` when more data is needed; `failed` is set on a protocol error.
final class FrameParser {
    private var buf = Data()
    private(set) var failed = false
    func feed(_ d: Data) { if !failed { buf.append(d) } }
    func next() -> (type: UInt8, payload: Data)? {
        guard !failed, buf.count >= 16 else { return nil }
        let b = [UInt8](buf.prefix(16))
        let magic = (UInt16(b[0]) << 8) | UInt16(b[1])
        let len = (Int(b[4]) << 24) | (Int(b[5]) << 16) | (Int(b[6]) << 8) | Int(b[7])
        if magic != 0x5353 || b[2] != 1 || len > 16 * 1024 * 1024 { failed = true; return nil }
        guard buf.count >= 16 + len else { return nil }
        let payload = Data(buf[buf.startIndex + 16 ..< buf.startIndex + 16 + len])
        buf = Data(buf.dropFirst(16 + len))
        return (b[3], payload)
    }
}

func nowNs() -> UInt64 { DispatchTime.now().uptimeNanoseconds }
