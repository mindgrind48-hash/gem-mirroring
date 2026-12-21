import Foundation
import ReplayKit
import GemMirroringProtocol

/// Minimal Milestone 1 Broadcast Upload Extension entry point.
/// Note: Apple deprecated RPBroadcastSampleHandler in iOS 27.0 in favor of ScreenCaptureKit.
/// This target is maintained for Control Center broadcast triggers and compatibility fallback.
/// Actual VideoToolbox encoding and GEMM v1 transport are scheduled for Milestones 3 and 4.
final class SampleHandler: RPBroadcastSampleHandler {

    override func broadcastStarted(withSetupInfo setupInfo: [String: NSObject]?) {
        let error = NSError(
            domain: "com.gemmirroring.broadcast",
            code: 1001,
            userInfo: [
                NSLocalizedDescriptionKey: "Gem Mirroring Milestone 1 foundation build: broadcast capture pipeline is scheduled for Milestone 3."
            ]
        )
        finishBroadcastWithError(error)
    }

    override func broadcastPaused() {}

    override func broadcastResumed() {}

    override func broadcastFinished() {}

    override func processSampleBuffer(_ sampleBuffer: CMSampleBuffer, with sampleBufferType: RPSampleBufferType) {
        // Intentionally empty in Milestone 1.
    }
}
