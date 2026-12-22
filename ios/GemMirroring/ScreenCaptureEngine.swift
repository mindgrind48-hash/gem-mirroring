import Foundation
import Combine
import CoreMedia
import CoreVideo
import ImageIO
import AVFoundation
@preconcurrency import ScreenCaptureKit
import GemMirroringProtocol

/// Primary iOS 27+ full-display ScreenCaptureKit capture engine.
/// Never rotates pixels on-device; reads SCStreamFrameInfo.videoOrientation into the MCST header.
public final class ScreenCaptureEngine: NSObject, ObservableObject, @unchecked Sendable, @preconcurrency SCContentSharingPickerObserver, @preconcurrency SCStreamDelegate, @preconcurrency SCStreamOutput {
    @MainActor @Published public private(set) var isCapturing = false
    @MainActor @Published public private(set) var statusMessage = "Idle"

    private let captureQueue = DispatchQueue(label: "com.gemmirroring.sck.capture", qos: .userInitiated)
    private let audioQueue = DispatchQueue(label: "com.gemmirroring.sck.audio", qos: .userInitiated)
    private let lock = NSLock()

    private let encoder: HardwareVideoEncoder
    private let transport: HybridTransportManager
    private let proAudio: ProAudioEngine
    private var stream: SCStream?

    public init(encoder: HardwareVideoEncoder, transport: HybridTransportManager, proAudio: ProAudioEngine) {
        self.encoder = encoder
        self.transport = transport
        self.proAudio = proAudio
        super.init()
    }

    @MainActor
    public func presentPickerAndStart() {
        do {
            try proAudio.activateSessionForCapture()
        } catch {
            statusMessage = "Audio session warning: \(error.localizedDescription)"
        }

        let picker = SCContentSharingPicker.shared
        var pickerConfig = SCContentSharingPickerConfiguration()
        pickerConfig.showsMicrophoneControl = true
        pickerConfig.showsCameraControl = true

        picker.defaultConfiguration = pickerConfig
        picker.add(self)
        picker.isActive = true
        statusMessage = "Select Entire Screen in Apple's sharing picker…"
        picker.present()
    }

    @MainActor
    public func stopCapture() {
        let picker = SCContentSharingPicker.shared
        picker.remove(self)
        picker.isActive = false

        lock.lock()
        let currentStream = stream
        stream = nil
        lock.unlock()

        isCapturing = false
        statusMessage = "Screen mirroring stopped."

        if let currentStream {
            Task {
                try? await currentStream.stopCapture()
            }
        }
    }

    public func contentSharingPicker(
        _ picker: SCContentSharingPicker,
        didUpdateWith filter: SCContentFilter,
        for existingStream: SCStream?
    ) {
        Task { @MainActor [weak self] in
            await self?.startStream(filter: filter, replacing: existingStream)
        }
    }

    public func contentSharingPicker(_ picker: SCContentSharingPicker, didCancelFor existingStream: SCStream?) {
        Task { @MainActor [weak self] in
            if existingStream == nil {
                self?.stopCapture()
            }
        }
    }

    public func contentSharingPickerStartDidFailWithError(_ error: any Error) {
        Task { @MainActor [weak self] in
            self?.statusMessage = "ScreenCaptureKit picker failed: \(error.localizedDescription)"
            self?.isCapturing = false
        }
    }

    @MainActor
    private func startStream(filter: SCContentFilter, replacing existingStream: SCStream?) async {
        lock.lock()
        let old = stream ?? existingStream
        lock.unlock()
        if let old {
            try? await old.stopCapture()
        }

        let cfg = encoder.currentConfig()
        let streamCfg = SCStreamConfiguration()
        streamCfg.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
        streamCfg.minimumFrameInterval = CMTime(value: 1, timescale: CMTimeScale(max(15, cfg.fps)))
        streamCfg.queueDepth = 3
        streamCfg.capturesAudio = true
        streamCfg.captureMicrophone = true
        streamCfg.showsCursor = false

        let newStream = SCStream(filter: filter, configuration: streamCfg, delegate: self)
        do {
            try newStream.addStreamOutput(self, type: .screen, sampleHandlerQueue: captureQueue)
            try newStream.addStreamOutput(self, type: .audio, sampleHandlerQueue: audioQueue)
            try newStream.addStreamOutput(self, type: .microphone, sampleHandlerQueue: audioQueue)
            try await newStream.startCapture()
            lock.lock()
            stream = newStream
            lock.unlock()
            isCapturing = true
            statusMessage = "Mirroring active via ScreenCaptureKit"
        } catch {
            statusMessage = "ScreenCaptureKit start failed: \(error.localizedDescription)"
            isCapturing = false
        }
    }

    public func stream(_ stream: SCStream, didStopWithError error: any Error) {
        Task { @MainActor [weak self] in
            self?.isCapturing = false
            self?.statusMessage = "ScreenCaptureKit stopped: \(error.localizedDescription)"
        }
    }

    public func stream(
        _ stream: SCStream,
        didOutputSampleBuffer sampleBuffer: CMSampleBuffer,
        of type: SCStreamOutputType
    ) {
        guard CMSampleBufferIsValid(sampleBuffer) else { return }

        switch type {
        case .screen:
            guard let pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
            let rotation = extractOrientation(from: sampleBuffer)
            let pts = CMSampleBufferGetPresentationTimeStamp(sampleBuffer)
            encoder.encode(
                pixelBuffer: pixelBuffer,
                pts: pts,
                rotation: rotation,
                isCameraMode: false,
                mirrorHorizontal: false
            )

        case .audio:
            forwardAudio(sampleBuffer: sampleBuffer, isAppAudio: true)

        case .microphone:
            forwardAudio(sampleBuffer: sampleBuffer, isAppAudio: false)

        @unknown default:
            break
        }
    }

    private func extractOrientation(from sampleBuffer: CMSampleBuffer) -> McstRotation {
        guard let attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, createIfNecessary: false) as? [[SCStreamFrameInfo: Any]],
              let first = attachments.first,
              let rawVal = first[.videoOrientation] as? UInt32,
              let cgOrientation = CGImagePropertyOrientation(rawValue: rawVal) else {
            return .deg0
        }
        return McstRotation.from(cgOrientation: cgOrientation).rotation
    }

    private func forwardAudio(sampleBuffer: CMSampleBuffer, isAppAudio: Bool) {
        guard let formatDesc = CMSampleBufferGetFormatDescription(sampleBuffer),
              let asbdPtr = CMAudioFormatDescriptionGetStreamBasicDescription(formatDesc) else { return }

        let asbd = asbdPtr.pointee
        guard asbd.mFormatID == kAudioFormatLinearPCM else { return }
        let channels = max(1, min(2, Int(asbd.mChannelsPerFrame)))
        let sampleRate = UInt32(max(8000, min(192_000, Int(asbd.mSampleRate.rounded()))))
        let isFloat = (asbd.mFormatFlags & kAudioFormatFlagIsFloat) != 0
        let isBigEndian = (asbd.mFormatFlags & kAudioFormatFlagIsBigEndian) != 0
        let isNonInterleaved = (asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0

        let frameCount = CMSampleBufferGetNumSamples(sampleBuffer)
        guard frameCount > 0 else { return }

        var neededListSize = 0
        CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sampleBuffer,
            bufferListSizeNeededOut: &neededListSize,
            bufferListOut: nil,
            bufferListSize: 0,
            blockBufferAllocator: nil,
            blockBufferMemoryAllocator: nil,
            flags: 0,
            blockBufferOut: nil
        )
        guard neededListSize > 0 else { return }

        let rawList = UnsafeMutableRawPointer.allocate(byteCount: neededListSize, alignment: MemoryLayout<AudioBufferList>.alignment)
        defer { rawList.deallocate() }
        let ablPtr = rawList.bindMemory(to: AudioBufferList.self, capacity: 1)
        var blockBuffer: CMBlockBuffer?

        let status = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sampleBuffer,
            bufferListSizeNeededOut: nil,
            bufferListOut: ablPtr,
            bufferListSize: neededListSize,
            blockBufferAllocator: nil,
            blockBufferMemoryAllocator: nil,
            flags: kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment,
            blockBufferOut: &blockBuffer
        )
        guard status == noErr else { return }

        let audioBuffers = UnsafeMutableAudioBufferListPointer(ablPtr)
        var rawBytes = Data()
        for ab in audioBuffers {
            if let ptr = ab.mData, ab.mDataByteSize > 0 {
                rawBytes.append(Data(bytes: ptr, count: Int(ab.mDataByteSize)))
            }
        }
        guard !rawBytes.isEmpty else { return }

        let layout: PcmInputLayout
        if isFloat && asbd.mBitsPerChannel == 32 {
            layout = isNonInterleaved ? .float32Planar : .float32Interleaved
        } else if asbd.mBitsPerChannel == 16 {
            layout = isBigEndian ? .int16BigEndianInterleaved : .int16LittleEndianInterleaved
        } else {
            return
        }

        let s16Le = PcmAudioNormalizer.normalizeToS16LE(data: rawBytes, layout: layout, channels: channels)
        guard !s16Le.isEmpty else { return }

        let tsMs = UInt64(DispatchTime.now().uptimeNanoseconds / 1_000_000)
        transport.sendAudio(s16LePcm: s16Le, sampleRate: sampleRate, channels: UInt16(channels), isAppAudio: isAppAudio, timestampMs: tsMs)
    }
}
