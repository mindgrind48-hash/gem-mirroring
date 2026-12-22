import Foundation
import CoreMedia
import CoreVideo
import VideoToolbox
import GemMirroringProtocol

public enum VideoResolutionPreset: String, CaseIterable, Sendable {
    case native = "native"
    case p720 = "720p"
    case p1080 = "1080p"
    case k2 = "2k"
    case k4 = "4k"

    public var maxBounds: (width: Int, height: Int)? {
        switch self {
        case .native: return nil
        case .p720: return (1280, 720)
        case .p1080: return (1920, 1080)
        case .k2: return (2560, 1440)
        case .k4: return (3840, 2160)
        }
    }
}

public struct VideoEncoderConfig: Equatable, Sendable {
    public var codec: String // "h264" or "hevc"
    public var resolution: VideoResolutionPreset
    public var fps: Int
    public var bitrateMbps: Int

    public init(
        codec: String = "hevc",
        resolution: VideoResolutionPreset = .native,
        fps: Int = 60,
        bitrateMbps: Int = 20
    ) {
        self.codec = codec
        self.resolution = resolution
        self.fps = max(15, min(120, fps))
        self.bitrateMbps = max(2, min(50, bitrateMbps))
    }

    public var useHEVC: Bool { codec.lowercased() == "hevc" }
}

/// Real-time low-latency VideoToolbox encoder outputting Annex-B elementary streams
/// with SPS/PPS/(VPS) prefixed on every IDR keyframe. Never rotates pixels on-device.
public final class HardwareVideoEncoder: @unchecked Sendable {
    private let lock = NSLock()
    private var session: VTCompressionSession?
    private var transferSession: VTPixelTransferSession?
    private var scaledPool: CVPixelBufferPool?

    private var config = VideoEncoderConfig()
    private var inputWidth = 0
    private var inputHeight = 0
    private var encodeWidth = 0
    private var encodeHeight = 0
    private var forceNextKeyframe = true
    private var lastSubmittedPts = CMTime.invalid
    private var cachedParameterSets = Data()

    public var onEncodedAccessUnit: (@Sendable (
        _ annexB: Data,
        _ isHEVC: Bool,
        _ isKeyframe: Bool,
        _ width: Int,
        _ height: Int,
        _ rotation: McstRotation,
        _ isCameraMode: Bool,
        _ mirrorHorizontal: Bool,
        _ timestampMs: UInt64
    ) -> Void)?

    public init() {}

    deinit {
        invalidate()
    }

    public func updateConfig(_ newConfig: VideoEncoderConfig) {
        lock.lock()
        let needsReset = (newConfig.useHEVC != config.useHEVC) || (newConfig.resolution != config.resolution)
        config = newConfig
        if needsReset, let old = session {
            VTCompressionSessionInvalidate(old)
            session = nil
        } else if let activeSession = session {
            let bps = newConfig.bitrateMbps * 1_000_000
            VTSessionSetProperty(activeSession, key: kVTCompressionPropertyKey_AverageBitRate, value: bps as CFNumber)
            VTSessionSetProperty(activeSession, key: kVTCompressionPropertyKey_ExpectedFrameRate, value: newConfig.fps as CFNumber)
            VTSessionSetProperty(activeSession, key: kVTCompressionPropertyKey_MaxKeyFrameInterval, value: max(1, newConfig.fps * 2) as CFNumber)
        }
        forceNextKeyframe = true
        lock.unlock()
    }

    public func currentConfig() -> VideoEncoderConfig {
        lock.lock()
        defer { lock.unlock() }
        return config
    }

    public func requestKeyframe() {
        lock.lock()
        forceNextKeyframe = true
        lock.unlock()
    }

    public func invalidate() {
        lock.lock()
        if let s = session {
            VTCompressionSessionInvalidate(s)
            session = nil
        }
        if let t = transferSession {
            VTPixelTransferSessionInvalidate(t)
            transferSession = nil
        }
        scaledPool = nil
        inputWidth = 0
        inputHeight = 0
        forceNextKeyframe = true
        lock.unlock()
    }

    public func encode(
        pixelBuffer: CVPixelBuffer,
        pts: CMTime,
        rotation: McstRotation,
        isCameraMode: Bool,
        mirrorHorizontal: Bool
    ) {
        let srcW = CVPixelBufferGetWidth(pixelBuffer)
        let srcH = CVPixelBufferGetHeight(pixelBuffer)
        guard srcW > 0, srcH > 0 else { return }

        lock.lock()
        let cfg = config
        let minInterval = 1.0 / Double(max(1, cfg.fps))
        if lastSubmittedPts.isValid && pts.isValid {
            let dt = CMTimeGetSeconds(CMTimeSubtract(pts, lastSubmittedPts))
            if dt > 0 && dt + 0.0005 < minInterval {
                lock.unlock()
                return
            }
        }
        lastSubmittedPts = pts

        if session == nil || inputWidth != srcW || inputHeight != srcH {
            rebuildSessionLocked(using: pixelBuffer, srcW: srcW, srcH: srcH, cfg: cfg)
        }
        guard let activeSession = session else {
            lock.unlock()
            return
        }

        var bufferToEncode = pixelBuffer
        if let pool = scaledPool, let transfer = transferSession {
            var dstBuffer: CVPixelBuffer?
            if CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &dstBuffer) == kCVReturnSuccess,
               let dst = dstBuffer,
               VTPixelTransferSessionTransferImage(transfer, from: pixelBuffer, to: dst) == noErr {
                bufferToEncode = dst
            }
        }

        let shouldForceKey = forceNextKeyframe
        forceNextKeyframe = false
        let outW = encodeWidth
        let outH = encodeHeight
        let useHevc = cfg.useHEVC
        let callback = onEncodedAccessUnit
        lock.unlock()

        let frameProps: CFDictionary? = shouldForceKey
            ? ([kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary)
            : nil

        let captureMs = UInt64(DispatchTime.now().uptimeNanoseconds / 1_000_000)

        VTCompressionSessionEncodeFrame(
            activeSession,
            imageBuffer: bufferToEncode,
            presentationTimeStamp: pts.isValid ? pts : CMTime(value: Int64(captureMs), timescale: 1000),
            duration: .invalid,
            frameProperties: frameProps,
            infoFlagsOut: nil
        ) { [weak self] status, _, sampleBuffer in
            guard let self, status == noErr, let sb = sampleBuffer else { return }
            self.emitAnnexB(
                sampleBuffer: sb,
                useHEVC: useHevc,
                width: outW,
                height: outH,
                rotation: rotation,
                isCameraMode: isCameraMode,
                mirrorHorizontal: mirrorHorizontal,
                timestampMs: captureMs,
                handler: callback
            )
        }
    }

    private func rebuildSessionLocked(using source: CVPixelBuffer, srcW: Int, srcH: Int, cfg: VideoEncoderConfig) {
        if let old = session { VTCompressionSessionInvalidate(old); session = nil }
        if let oldT = transferSession { VTPixelTransferSessionInvalidate(oldT); transferSession = nil }
        scaledPool = nil

        var outW = max(2, srcW & ~1)
        var outH = max(2, srcH & ~1)

        if let bounds = cfg.resolution.maxBounds {
            let boundW = srcW >= srcH ? bounds.width : bounds.height
            let boundH = srcW >= srcH ? bounds.height : bounds.width
            let scale = min(1.0, min(Double(boundW) / Double(srcW), Double(boundH) / Double(srcH)))
            outW = max(2, (Int(Double(srcW) * scale) / 2) * 2)
            outH = max(2, (Int(Double(srcH) * scale) / 2) * 2)
        }

        if outW != srcW || outH != srcH {
            var transfer: VTPixelTransferSession?
            if VTPixelTransferSessionCreate(allocator: kCFAllocatorDefault, pixelTransferSessionOut: &transfer) == noErr,
               let transfer {
                VTSessionSetProperty(transfer, key: kVTPixelTransferPropertyKey_ScalingMode, value: kVTScalingMode_Letterbox)
                let pixFmt = CVPixelBufferGetPixelFormatType(source)
                let poolAttrs: [CFString: Any] = [kCVPixelBufferPoolMinimumBufferCountKey: 3]
                let bufAttrs: [CFString: Any] = [
                    kCVPixelBufferPixelFormatTypeKey: pixFmt,
                    kCVPixelBufferWidthKey: outW,
                    kCVPixelBufferHeightKey: outH,
                    kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary
                ]
                var pool: CVPixelBufferPool?
                if CVPixelBufferPoolCreate(kCFAllocatorDefault, poolAttrs as CFDictionary, bufAttrs as CFDictionary, &pool) == kCVReturnSuccess {
                    transferSession = transfer
                    scaledPool = pool
                } else {
                    VTPixelTransferSessionInvalidate(transfer)
                    outW = srcW
                    outH = srcH
                }
            }
        }

        var created: VTCompressionSession?
        let codecType = cfg.useHEVC ? kCMVideoCodecType_HEVC : kCMVideoCodecType_H264
        let status = VTCompressionSessionCreate(
            allocator: nil,
            width: Int32(outW),
            height: Int32(outH),
            codecType: codecType,
            encoderSpecification: nil,
            imageBufferAttributes: nil,
            compressedDataAllocator: nil,
            outputCallback: nil,
            refcon: nil,
            compressionSessionOut: &created
        )
        guard status == noErr, let sess = created else { return }

        let bps = cfg.bitrateMbps * 1_000_000
        VTSessionSetProperty(sess, key: kVTCompressionPropertyKey_RealTime, value: kCFBooleanTrue)
        VTSessionSetProperty(sess, key: kVTCompressionPropertyKey_AllowFrameReordering, value: kCFBooleanFalse)
        VTSessionSetProperty(
            sess,
            key: kVTCompressionPropertyKey_ProfileLevel,
            value: cfg.useHEVC ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_H264_High_AutoLevel
        )
        VTSessionSetProperty(sess, key: kVTCompressionPropertyKey_AverageBitRate, value: bps as CFNumber)
        VTSessionSetProperty(sess, key: kVTCompressionPropertyKey_DataRateLimits, value: [bps * 2 / 8, 1] as CFArray)
        VTSessionSetProperty(sess, key: kVTCompressionPropertyKey_ExpectedFrameRate, value: cfg.fps as CFNumber)
        VTSessionSetProperty(sess, key: kVTCompressionPropertyKey_MaxKeyFrameInterval, value: max(1, cfg.fps * 2) as CFNumber)
        VTCompressionSessionPrepareToEncodeFrames(sess)

        session = sess
        inputWidth = srcW
        inputHeight = srcH
        encodeWidth = outW
        encodeHeight = outH
        forceNextKeyframe = true
    }

    private func emitAnnexB(
        sampleBuffer: CMSampleBuffer,
        useHEVC: Bool,
        width: Int,
        height: Int,
        rotation: McstRotation,
        isCameraMode: Bool,
        mirrorHorizontal: Bool,
        timestampMs: UInt64,
        handler: (@Sendable (Data, Bool, Bool, Int, Int, McstRotation, Bool, Bool, UInt64) -> Void)?
    ) {
        guard let handler,
              let formatDesc = CMSampleBufferGetFormatDescription(sampleBuffer),
              let blockBuf = CMSampleBufferGetDataBuffer(sampleBuffer) else { return }

        var isKeyframe = true
        if let attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, createIfNecessary: false) as? [[CFString: Any]],
           let first = attachments.first {
            isKeyframe = !((first[kCMSampleAttachmentKey_NotSync] as? Bool) ?? false)
        }

        let startCode = Data([0, 0, 0, 1])
        var psData = Data()
        var nalLengthFieldSize: Int32 = 4
        var paramCount = 0

        func extractParamSet(_ index: Int) -> Data? {
            var ptr: UnsafePointer<UInt8>?
            var size = 0
            var count = 0
            var nalLen: Int32 = 4
            let res = useHEVC
                ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(
                    formatDesc, parameterSetIndex: index, parameterSetPointerOut: &ptr,
                    parameterSetSizeOut: &size, parameterSetCountOut: &count, nalUnitHeaderLengthOut: &nalLen)
                : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(
                    formatDesc, parameterSetIndex: index, parameterSetPointerOut: &ptr,
                    parameterSetSizeOut: &size, parameterSetCountOut: &count, nalUnitHeaderLengthOut: &nalLen)
            guard res == noErr, let p = ptr else { return nil }
            paramCount = count
            nalLengthFieldSize = nalLen
            return Data(bytes: p, count: size)
        }

        if extractParamSet(0) != nil {
            for i in 0..<paramCount {
                if let ps = extractParamSet(i) {
                    psData.append(startCode)
                    psData.append(ps)
                }
            }
        }

        lock.lock()
        if isKeyframe && !psData.isEmpty {
            cachedParameterSets = psData
        }
        let activeParams = cachedParameterSets
        lock.unlock()

        var totalLen = 0
        var dataPtr: UnsafeMutablePointer<Int8>?
        guard CMBlockBufferGetDataPointer(blockBuf, atOffset: 0, lengthAtOffsetOut: nil, totalLengthOut: &totalLen, dataPointerOut: &dataPtr) == noErr,
              let base = dataPtr else { return }

        var annexB = Data(capacity: totalLen + activeParams.count + 64)
        if isKeyframe && !activeParams.isEmpty {
            annexB.append(activeParams)
        }

        var offset = 0
        let nl = Int(nalLengthFieldSize)
        while offset + nl <= totalLen {
            var nalSize = 0
            for i in 0..<nl {
                nalSize = (nalSize << 8) | Int(UInt8(bitPattern: base[offset + i]))
            }
            offset += nl
            guard nalSize > 0, offset + nalSize <= totalLen else { break }
            annexB.append(startCode)
            annexB.append(Data(bytes: base + offset, count: nalSize))
            offset += nalSize
        }

        handler(annexB, useHEVC, isKeyframe, width, height, rotation, isCameraMode, mirrorHorizontal, timestampMs)
    }
}
