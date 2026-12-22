import XCTest
@testable import GemMirroring

final class JpegFrameFramingTests: XCTestCase {
    private let jpeg = Data([0xFF, 0xD8, 0xFF, 0xD9])

    func testPacketUsesFourByteBigEndianLengthThenJpeg() throws {
        let packet = try JpegFrameFraming.makePacket(from: jpeg)
        XCTAssertEqual(Array(packet.prefix(4)), [0x00, 0x00, 0x00, 0x04])
        XCTAssertEqual(Data(packet.dropFirst(4)), jpeg)
    }

    func testRejectsNonJpegPayload() {
        XCTAssertThrowsError(
            try JpegFrameFraming.makePacket(from: Data([0x00, 0x01, 0x02, 0x03]))
        ) { error in
            XCTAssertEqual(error as? JpegFrameFramingError, .invalidJPEG)
        }
    }

    func testRejectsOversizedJpegPayload() {
        var oversized = Data([0xFF, 0xD8])
        oversized.append(Data(repeating: 0x00, count: JpegFrameFraming.maximumFrameBytes - 1))
        oversized.append(contentsOf: [0xFF, 0xD9])

        XCTAssertThrowsError(try JpegFrameFraming.makePacket(from: oversized)) { error in
            XCTAssertEqual(error as? JpegFrameFramingError, .frameTooLarge)
        }
    }
}
