import XCTest
@testable import GemMirroringProtocol

final class GemmPacketHeaderTests: XCTestCase {

    private static let goldenBytes: [UInt8] = [
        0x47, 0x45, 0x4D, 0x4D, // magic "GEMM"
        0x01,                   // version 1
        0x02,                   // messageType VideoFrame
        0x00, 0x01,             // flags Keyframe
        0x00, 0x00, 0x00, 0x01, // streamId 1
        0x00, 0x00, 0x00, 0x2A, // sequenceNumber 42
        0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x42, 0x40, // ptsMicros 1_000_000
        0x00, 0x00, 0x04, 0x00  // payloadLength 1024
    ]

    func testEncodeMatchesGoldenVector() throws {
        let header = GemmPacketHeader(
            messageType: .videoFrame,
            flags: [.keyframe],
            streamId: 1,
            sequenceNumber: 42,
            ptsMicros: 1_000_000,
            payloadLength: 1024
        )

        let encoded = try header.encode()
        XCTAssertEqual(encoded.count, GemmPacketHeader.byteSize)
        XCTAssertEqual([UInt8](encoded), Self.goldenBytes)
    }

    func testDecodeGoldenVector() throws {
        let decoded = try GemmPacketHeader.decode(from: Data(Self.goldenBytes))
        XCTAssertEqual(decoded.version, 1)
        XCTAssertEqual(decoded.messageType, .videoFrame)
        XCTAssertEqual(decoded.flags, [.keyframe])
        XCTAssertEqual(decoded.streamId, 1)
        XCTAssertEqual(decoded.sequenceNumber, 42)
        XCTAssertEqual(decoded.ptsMicros, 1_000_000)
        XCTAssertEqual(decoded.payloadLength, 1024)
    }

    func testRejectsInvalidMagic() {
        var bad = Self.goldenBytes
        bad[0] = 0x00
        XCTAssertThrowsError(try GemmPacketHeader.decode(from: Data(bad))) { error in
            XCTAssertEqual(error as? GemmPacketError, .invalidMagic(0x00454D4D))
        }
    }

    func testRejectsOversizedControlPayload() {
        let header = GemmPacketHeader(
            messageType: .controlJson,
            streamId: 0,
            sequenceNumber: 1,
            ptsMicros: 0,
            payloadLength: GemmPacketHeader.maxControlPayloadBytes + 1
        )
        XCTAssertThrowsError(try header.encode()) { error in
            XCTAssertEqual(
                error as? GemmPacketError,
                .payloadTooLarge(
                    actual: GemmPacketHeader.maxControlPayloadBytes + 1,
                    maxAllowed: GemmPacketHeader.maxControlPayloadBytes
                )
            )
        }
    }

    func testControlEnvelopeRoundTrip() throws {
        let config = GemmStreamConfiguration(
            mode: .screenMirroring,
            codec: .hevc,
            targetWidth: 1920,
            targetHeight: 1080,
            targetFps: 60,
            targetBitrateBps: 15_000_000,
            qualityPreset: .lowLatency
        )
        let envelope = GemmControlEnvelope(
            messageId: "msg-001",
            sessionId: "sess-001",
            type: "configure_stream",
            timestampMicros: 123_456,
            payload: config
        )

        let data = try JSONEncoder().encode(envelope)
        let decoded = try JSONDecoder().decode(GemmControlEnvelope<GemmStreamConfiguration>.self, from: data)
        XCTAssertEqual(decoded.payload, config)
        XCTAssertEqual(decoded.protocolVersion, "1.0")
    }
}
