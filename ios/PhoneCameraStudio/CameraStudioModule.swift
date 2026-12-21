import Foundation
import GemMirroringProtocol

/// Architectural contract for the independent Phone Camera Studio module (Milestone 7).
/// Separate from ReplayKit / ScreenCaptureKit and completely independent from Gem Camera.
public enum CameraStudioError: Error, Equatable, Sendable {
    case notImplementedInMilestone1
    case backgroundCaptureProhibited
    case unsupportedFormat
}

public protocol CameraStudioController: Sendable {
    func enumerateHardwareCapabilities() async throws -> [GemmCameraCapability]
    func startCapture(configuration: GemmStreamConfiguration) async throws
    func stopCapture() async
}
