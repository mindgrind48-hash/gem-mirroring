import XCTest
import ImageIO
@testable import GemMirroringProtocol

final class McstProtocolTests: XCTestCase {
    private static let goldenBytes: [UInt8] = [
        0x4D, 0x43, 0x53, 0x54, // "MCST"
        0x02,                   // version 2
        0x02,                   // packet_type 2 (HEVC)
        0x00, 0x05,             // flags: rotation 1 (90 CW) | keyframe (0x0004)
        0x0B, 0x34,             // width 2868
        0x05, 0x28,             // height 1320
        0x00, 0x00, 0x10, 0x00, // payload_len 4096
        0x00, 0x00, 0x00, 0x00, 0x49, 0x96, 0x02, 0xD2 // timestamp_ms 1234567890
    ]

    func testEncodeMatchesGoldenVector() throws {
        let flags = McstPacketFlags.keyframe.withRotation(.deg90Cw)
        let header = McstPacketHeader(
            packetType: .hevc,
            flags: flags,
            width: 2868,
            height: 1320,
            payloadLength: 4096,
            timestampMs: 1_234_567_890
        )
        let encoded = try header.encode()
        XCTAssertEqual(encoded.count, McstPacketHeader.byteSize)
        XCTAssertEqual([UInt8](encoded), Self.goldenBytes)
    }

    func testDecodeGoldenVector() throws {
        let decoded = try McstPacketHeader.decode(from: Data(Self.goldenBytes))
        XCTAssertEqual(decoded.version, 2)
        XCTAssertEqual(decoded.packetType, .hevc)
        XCTAssertEqual(decoded.flags.rotation, .deg90Cw)
        XCTAssertTrue(decoded.flags.contains(.keyframe))
        XCTAssertEqual(decoded.width, 2868)
        XCTAssertEqual(decoded.height, 1320)
        XCTAssertEqual(decoded.payloadLength, 4096)
        XCTAssertEqual(decoded.timestampMs, 1_234_567_890)
    }

    func testCGImageOrientationMapping() {
        XCTAssertEqual(McstRotation.from(cgOrientation: .up).rotation, .deg0)
        XCTAssertEqual(McstRotation.from(cgOrientation: .right).rotation, .deg90Cw)
        XCTAssertEqual(McstRotation.from(cgOrientation: .down).rotation, .deg180)
        XCTAssertEqual(McstRotation.from(cgOrientation: .left).rotation, .deg90Ccw)
    }

    func testAudioSubheaderAndPcmNormalization() throws {
        let sub = McstAudioSubheader(sampleRate: 48_000, channels: 2, bitDepth: 16)
        let encoded = try sub.encode()
        XCTAssertEqual([UInt8](encoded), [0x00, 0x00, 0xBB, 0x80, 0x00, 0x02, 0x00, 0x10])
        XCTAssertEqual(try McstAudioSubheader.decode(from: encoded), sub)

        // Planar Float32 -> interleaved S16LE
        let floats: [Float] = [0.5, -0.5, 1.5, -1.5]
        let raw = floats.withUnsafeBytes { Data($0) }
        let normalized = PcmAudioNormalizer.normalizeToS16LE(data: raw, layout: .float32Planar, channels: 2)
        XCTAssertEqual(normalized.count, 8)
    }

    func testStreamFramerAndControlJson() throws {
        let cmdJson = """
        {"command":"set_video_config","codec":"hevc","resolution":"4k","fps":60,"bitrate_mbps":30}
        """.data(using: .utf8)!
        let cmd = try JSONDecoder().decode(McstControlCommand.self, from: cmdJson)
        XCTAssertEqual(cmd.command, "set_video_config")
        XCTAssertEqual(cmd.bitrateMbps, 30)

        let packet = try McstPacketHeader.encodePacket(
            packetType: .controlJson,
            payload: cmdJson,
            timestampMs: 999
        )
        let framer = McstStreamFramer()
        framer.feed(packet.prefix(10))
        XCTAssertNil(try framer.nextPacket())
        framer.feed(packet.dropFirst(10))
        let parsed = try framer.nextPacket()
        XCTAssertNotNil(parsed)
        XCTAssertEqual(parsed?.header.packetType, .controlJson)
        XCTAssertEqual(parsed?.payload, cmdJson)
    }
}
