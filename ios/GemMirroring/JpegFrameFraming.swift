import Foundation

enum JpegFrameFramingError: Error, Equatable {
    case invalidJPEG
    case frameTooLarge
}

enum JpegFrameFraming {
    static let headerByteCount = 4
    static let maximumFrameBytes = 4 * 1024 * 1024

    /// One frame is a 4-byte unsigned big-endian length followed by JPEG bytes.
    static func makePacket(from jpeg: Data) throws -> Data {
        guard isJPEG(jpeg) else {
            throw JpegFrameFramingError.invalidJPEG
        }
        guard jpeg.count <= maximumFrameBytes else {
            throw JpegFrameFramingError.frameTooLarge
        }

        var packet = Data(capacity: headerByteCount + jpeg.count)
        var length = UInt32(jpeg.count).bigEndian
        withUnsafeBytes(of: &length) { packet.append(contentsOf: $0) }
        packet.append(jpeg)
        return packet
    }

    private static func isJPEG(_ data: Data) -> Bool {
        guard data.count >= 4 else { return false }
        return data[data.startIndex] == 0xFF
            && data[data.startIndex + 1] == 0xD8
            && data[data.endIndex - 2] == 0xFF
            && data[data.endIndex - 1] == 0xD9
    }
}
