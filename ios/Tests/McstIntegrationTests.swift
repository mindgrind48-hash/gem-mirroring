import XCTest
@testable import GemMirroring
import GemMirroringProtocol

final class McstIntegrationTests: XCTestCase {
    func testEncoderResolutionPresetBounds() {
        XCTAssertNil(VideoResolutionPreset.native.maxBounds)
        XCTAssertEqual(VideoResolutionPreset.k4.maxBounds?.width, 3840)
        XCTAssertEqual(VideoResolutionPreset.k4.maxBounds?.height, 2160)
        XCTAssertEqual(VideoResolutionPreset.p1080.maxBounds?.width, 1920)
    }

    func testVideoEncoderConfigClampsBitrateAndFps() {
        let cfg = VideoEncoderConfig(codec: "hevc", resolution: .k4, fps: 240, bitrateMbps: 99)
        XCTAssertEqual(cfg.fps, 120)
        XCTAssertEqual(cfg.bitrateMbps, 50)
        XCTAssertTrue(cfg.useHEVC)
    }
}
