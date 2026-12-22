import ReplayKit
import VideoToolbox
import Network
import CoreMedia
import AudioToolbox
import UIKit

/// Broadcast Upload Extension: receives raw screen frames from ReplayKit, encodes them with VideoToolbox
/// (hardware H.264/HEVC) and sends them to the PC over TCP using the screen-share protocol.
/// Memory budget is ~50 MB, so nothing is buffered beyond the frame being encoded.
class SampleHandler: RPBroadcastSampleHandler {
    private let q = DispatchQueue(label: "ss.net")
    private var browser: NWBrowser?
    private var usbListener: NWListener?
    private var conn: NWConnection?
    private var acked = false
    private var useHEVC = false
    private var seqs = [UInt8: UInt32]()
    private var parser = FrameParser()

    private let lock = NSLock()
    private var pending = 0            // video frames handed to the socket but not yet flushed
    private var pendingAudio = 0
    private var audioConfigSignature: String?
    private var forceKey = true
    private var session: VTCompressionSession?
    private var encW = 0, encH = 0
    private var targetFPS = 60
    private var targetBitrate = 20_000_000
    private var lastOutputPTS = CMTime.invalid
    private var maxOutputWidth = 0, maxOutputHeight = 0
    private var inputW = 0, inputH = 0
    private var outputBufferPool: CVPixelBufferPool?
    private var pixelTransferSession: VTPixelTransferSession?
    private var rotation: UInt8 = 0
    private var sentRotation: UInt8 = 255
    private var paramSets = Data()
    private var configSent = false

    // MARK: lifecycle
    override func broadcastStarted(withSetupInfo setupInfo: [String: NSObject]?) {
        startUSBListener()
        startWiFiBrowser()
        // Keep the ReplayKit broadcast alive while waiting: a USB tunnel may appear later,
        // and Wi-Fi discovery continues in parallel as the fallback transport.
    }

    override func broadcastFinished() {
        send(.bye, payload: { var w = ByteWriter(); w.u16(0); return w.data }())
        q.sync {}
        conn?.cancel()
        browser?.cancel()
        usbListener?.cancel()
        if let s = session { VTCompressionSessionInvalidate(s) }
        if let transfer = pixelTransferSession { VTPixelTransferSessionInvalidate(transfer) }
        pixelTransferSession = nil
        outputBufferPool = nil
    }

    // MARK: network
    // USB path: the Windows host can forward localhost:5505 to device TCP port 5005
    // using Apple's usbmux service and the iproxy utility.
    private func startUSBListener() {
        do {
            let listener = try NWListener(using: .tcp, on: NWEndpoint.Port(rawValue: 5005)!)
            listener.newConnectionHandler = { [weak self] incoming in
                guard let self else { incoming.cancel(); return }
                self.attach(incoming, transport: "USB")
            }
            listener.stateUpdateHandler = { [weak self] state in
                if case .failed(let error) = state {
                    self?.q.async {
                        // USB listener failure must not stop the normal Wi-Fi path.
                        NSLog("ScreenShare USB listener unavailable: %@", error.localizedDescription)
                    }
                }
            }
            usbListener = listener
            listener.start(queue: q)
        } catch {
            NSLog("ScreenShare could not start USB listener: %@", error.localizedDescription)
        }
    }

    private func startWiFiBrowser() {
        guard browser == nil else { return }
        let b = NWBrowser(for: .bonjour(type: "_screenshare._tcp", domain: nil), using: .tcp)
        browser = b
        b.browseResultsChangedHandler = { [weak self] results, _ in
            guard let self = self, self.conn == nil, let r = results.first else { return }
            self.connect(to: r.endpoint)
        }
        b.stateUpdateHandler = { state in
            if case .failed(let error) = state {
                NSLog("ScreenShare Wi-Fi discovery failed: %@", error.localizedDescription)
            }
        }
        b.start(queue: q)
    }

    private func connect(to endpoint: NWEndpoint) {
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        let connection = NWConnection(to: endpoint, using: NWParameters(tls: nil, tcp: tcp))
        attach(connection, transport: "Wi-Fi")
    }

    private func attach(_ connection: NWConnection, transport: String) {
        // A newly arriving USB session takes priority over the current Wi-Fi session.
        // If a USB session disconnects, Bonjour remains active and can reconnect over Wi-Fi.
        if let existing = conn, existing !== connection {
            existing.cancel()
        }
        conn = connection
        acked = false
        parser = FrameParser()
        seqs.removeAll(keepingCapacity: true)
        audioConfigSignature = nil
        lock.lock()
        forceKey = true
        lock.unlock()
        configSent = false
        sentRotation = 255
        let current = connection
        connection.stateUpdateHandler = { [weak self] state in
            guard let self else { return }
            switch state {
            case .ready:
                NSLog("ScreenShare connected over %@", transport)
                self.sendHello()
                self.receiveLoop(for: current)
            case .failed(let error):
                if self.conn === current {
                    self.conn = nil
                    self.acked = false
                    self.parser = FrameParser()
                    NSLog("ScreenShare %@ transport failed: %@", transport, error.localizedDescription)
                }
            case .cancelled:
                if self.conn === current {
                    self.conn = nil
                    self.acked = false
                    self.parser = FrameParser()
                    NSLog("ScreenShare %@ transport disconnected", transport)
                }
            default:
                break
            }
        }
        connection.start(queue: q)
    }

    private func sendHello() {
        var w = ByteWriter()
        w.u8(0); w.u16(1); w.u16(1); w.u8(3)
        w.u16(0); w.u16(0); w.u8(120)  // advertise the highest requested cap; receiver chooses a safe target
        let name = Array(UIDevice.current.name.utf8.prefix(255))
        w.u8(UInt8(name.count)); w.bytes(Data(name))
        send(.hello, payload: w.data)
    }

    private func send(_ type: MsgType, payload: Data, counted: Bool = false) {
        let isAudioFrame = type == .audioFrame
        lock.lock()
        if isAudioFrame && pendingAudio >= 4 {
            lock.unlock()
            return
        }
        if isAudioFrame { pendingAudio += 1 }
        lock.unlock()

        guard let target = conn else {
            lock.lock()
            if counted { pending = max(0, pending - 1) }
            if isAudioFrame { pendingAudio = max(0, pendingAudio - 1) }
            lock.unlock()
            return
        }
        q.async { [weak self] in
            guard let self, self.conn === target else {
                if let self {
                    self.lock.lock()
                    if counted { self.pending = max(0, self.pending - 1) }
                    if isAudioFrame { self.pendingAudio = max(0, self.pendingAudio - 1) }
                    self.lock.unlock()
                }
                return
            }
            let sequence = self.seqs[type.rawValue] ?? 0
            self.seqs[type.rawValue] = sequence &+ 1
            let frame = encodeFrame(type: type, seq: sequence, payload: payload)
            target.send(content: frame, completion: .contentProcessed { [weak self] _ in
                if let self {
                    self.lock.lock()
                    if counted { self.pending = max(0, self.pending - 1) }
                    if isAudioFrame { self.pendingAudio = max(0, self.pendingAudio - 1) }
                    self.lock.unlock()
                }
            })
        }
    }

    private func receiveLoop(for connection: NWConnection) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, done, error in
            guard let self = self, self.conn === connection else { return }
            if let data, !data.isEmpty {
                self.parser.feed(data)
                while let message = self.parser.next() {
                    self.handle(type: message.type, payload: message.payload)
                }
                if self.parser.failed {
                    connection.cancel()
                    return
                }
            }
            if done || error != nil {
                connection.cancel()
                return
            }
            self.receiveLoop(for: connection)
        }
    }

    private func handle(type: UInt8, payload: Data) {
        switch type {
        case MsgType.helloAck.rawValue:
            var r = ByteReader(payload)
            _ = r.u8()
            let codec = r.u8()
            let requestedMaxWidth = Int(r.u16())  // zero means preserve native screen dimensions
            let requestedMaxHeight = Int(r.u16())
            let negotiatedFPS = Int(r.u8())
            let bitrateKbps = Int(r.u32())
            lock.lock()
            useHEVC = (codec == 2)
            maxOutputWidth = requestedMaxWidth
            maxOutputHeight = requestedMaxHeight
            targetFPS = max(1, min(120, negotiatedFPS == 0 ? 60 : negotiatedFPS))
            targetBitrate = max(1_000_000, min(80_000_000, bitrateKbps == 0 ? 20_000_000 : bitrateKbps * 1000))
            lastOutputPTS = .invalid
            acked = true
            lock.unlock()
        case MsgType.ping.rawValue:
            var r = ByteReader(payload); let t1 = r.u64(); let t2 = nowNs()
            var w = ByteWriter(); w.u64(t1); w.u64(t2); w.u64(nowNs())
            send(.pong, payload: w.data)
        case MsgType.requestKeyframe.rawValue:
            lock.lock(); forceKey = true; lock.unlock()
        case MsgType.bye.rawValue:
            finishBroadcastWithError(NSError(domain: "ScreenShare", code: 3, userInfo: [NSLocalizedDescriptionKey: "PC closed the connection"]))
        default: break
        }
    }

    // MARK: audio
    // Send ReplayKit app audio as bounded PCM S16LE frames. Microphone audio is deliberately
    // excluded in this baseline to avoid echo/feedback; app/system audio is the mirrored audio.
    private func processAppAudioSampleBuffer(_ sampleBuffer: CMSampleBuffer) {
        guard acked,
              let formatDescription = CMSampleBufferGetFormatDescription(sampleBuffer),
              let asbdPointer = CMAudioFormatDescriptionGetStreamBasicDescription(formatDescription),
              let blockBuffer = CMSampleBufferGetDataBuffer(sampleBuffer) else { return }

        let asbd = asbdPointer.pointee
        let channels = Int(asbd.mChannelsPerFrame)
        let sampleRate = Int(asbd.mSampleRate.rounded())
        let sourceBytesPerFrame = Int(asbd.mBytesPerFrame)
        let isInterleaved = (asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved) == 0
        let isLinearPCM = asbd.mFormatID == kAudioFormatLinearPCM
        let isSigned16 = isLinearPCM
            && (asbd.mFormatFlags & kAudioFormatFlagIsSignedInteger) != 0
            && (asbd.mFormatFlags & kAudioFormatFlagIsPacked) != 0
            && asbd.mBitsPerChannel == 16
        let isFloat32 = isLinearPCM
            && (asbd.mFormatFlags & kAudioFormatFlagIsFloat) != 0
            && asbd.mBitsPerChannel == 32

        guard isInterleaved, (channels == 1 || channels == 2),
              sampleRate >= 8000, sampleRate <= 96000,
              (isSigned16 || isFloat32) else {
            return
        }

        let sourceSampleBytes = isSigned16 ? 2 : 4
        guard sourceBytesPerFrame == channels * sourceSampleBytes else { return }
        let sourceByteCount = CMBlockBufferGetDataLength(blockBuffer)
        guard sourceByteCount > 0,
              sourceByteCount <= 256 * 1024,
              sourceByteCount % sourceBytesPerFrame == 0 else { return }

        let frameCount = sourceByteCount / sourceBytesPerFrame
        guard frameCount > 0, frameCount <= 8192 else { return }

        var source = Data(count: sourceByteCount)
        let copyStatus = source.withUnsafeMutableBytes { destination -> OSStatus in
            guard let base = destination.baseAddress else { return kCMBlockBufferBadLengthParameterErr }
            return CMBlockBufferCopyDataBytes(blockBuffer, atOffset: 0, dataLength: sourceByteCount, destination: base)
        }
        guard copyStatus == noErr else { return }

        // Normalize common ReplayKit Float32 PCM to interleaved signed 16-bit PCM.
        // The wire format stays explicitly S16LE regardless of the source ASBD.
        let pcm: Data
        if isSigned16 {
            pcm = source
        } else {
            var converted = Data(count: frameCount * channels * MemoryLayout<Int16>.size)
            source.withUnsafeBytes { sourceBytes in
                converted.withUnsafeMutableBytes { destinationBytes in
                    guard let input = sourceBytes.baseAddress?.assumingMemoryBound(to: Float.self),
                          let output = destinationBytes.baseAddress?.assumingMemoryBound(to: Int16.self) else { return }
                    let sampleCount = frameCount * channels
                    for index in 0..<sampleCount {
                        let value = max(-1.0, min(1.0, input[index]))
                        let scaled = value < 0
                            ? value * Float(Int16.min * -1)
                            : value * Float(Int16.max)
                        output[index] = Int16(max(Float(Int16.min), min(Float(Int16.max), scaled.rounded())))
                    }
                }
            }
            pcm = converted
        }

        let bytesPerFrame = channels * 2
        let signature = "\(sampleRate):\(channels):16"
        if audioConfigSignature != signature {
            var config = ByteWriter()
            config.u8(1) // codec 1 = signed 16-bit little-endian PCM
            config.u32(UInt32(sampleRate))
            config.u8(UInt8(channels))
            config.u8(16)
            config.u16(UInt16(bytesPerFrame))
            send(.audioConfig, payload: config.data)
            audioConfigSignature = signature
        }

        var frame = ByteWriter()
        frame.u64(nowNs())
        frame.u32(UInt32(frameCount))
        frame.bytes(pcm)
        send(.audioFrame, payload: frame.data)
    }

    // MARK: capture + encode
    override func processSampleBuffer(_ sampleBuffer: CMSampleBuffer, with sampleBufferType: RPSampleBufferType) {
        if sampleBufferType == .audioApp {
            processAppAudioSampleBuffer(sampleBuffer)
            return
        }
        guard sampleBufferType == .video, acked, let pb = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        let pts = CMSampleBufferGetPresentationTimeStamp(sampleBuffer)
        lock.lock()
        let backlog = pending
        var key = forceKey
        let fpsCap = targetFPS
        let minimumFrameInterval = 1.0 / Double(max(1, fpsCap))
        let previousPTS = lastOutputPTS
        lock.unlock()
        if backlog >= 3 && !key { return }  // PC/network is behind: drop the frame instead of buffering it
        if previousPTS.isValid {
            let elapsed = CMTimeGetSeconds(CMTimeSubtract(pts, previousPTS))
            if elapsed > 0 && elapsed + 0.0005 < minimumFrameInterval { return }
        }
        lock.lock(); lastOutputPTS = pts; lock.unlock()

        if let n = CMGetAttachment(sampleBuffer, key: RPVideoSampleOrientationKey as CFString, attachmentModeOut: nil) as? NSNumber {
            switch CGImagePropertyOrientation(rawValue: n.uint32Value) ?? .up {
            case .right: rotation = 1
            case .down: rotation = 2
            case .left: rotation = 3
            default: rotation = 0
            }
        }
        let w = CVPixelBufferGetWidth(pb), h = CVPixelBufferGetHeight(pb)
        if session == nil || w != inputW || h != inputH { makeSession(using: pb) }
        guard let s = session else { return }

        var encodeBuffer = pb
        if let pool = outputBufferPool, let transfer = pixelTransferSession {
            var scaledBuffer: CVPixelBuffer?
            guard CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &scaledBuffer) == kCVReturnSuccess,
                  let scaledBuffer else { return }
            guard VTPixelTransferSessionTransferImage(transfer, from: pb, to: scaledBuffer) == noErr else { return }
            encodeBuffer = scaledBuffer
        }

        if rotation != sentRotation { configSent = false }   // re-announce config when orientation changes
        var props: CFDictionary? = nil
        if key { props = [kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary }
        if key { lock.lock(); forceKey = false; lock.unlock() }
        key = false
        lock.lock(); pending += 1; lock.unlock()
        let capNs = nowNs()
        let st = VTCompressionSessionEncodeFrame(s, imageBuffer: encodeBuffer, presentationTimeStamp: pts, duration: .invalid,
                                                 frameProperties: props, infoFlagsOut: nil) { [weak self] status, _, sb in
            guard let self = self else { return }
            guard status == noErr, let sb = sb else { self.lock.lock(); self.pending -= 1; self.lock.unlock(); return }
            self.emit(sb, captureNs: capNs)
        }
        if st != noErr { lock.lock(); pending -= 1; lock.unlock() }
    }

    private func makeSession(using sourceBuffer: CVPixelBuffer) {
        if let old = session { VTCompressionSessionInvalidate(old); session = nil }
        if let oldTransfer = pixelTransferSession { VTPixelTransferSessionInvalidate(oldTransfer) }
        pixelTransferSession = nil
        outputBufferPool = nil

        let sourceWidth = CVPixelBufferGetWidth(sourceBuffer)
        let sourceHeight = CVPixelBufferGetHeight(sourceBuffer)
        let pixelFormat = CVPixelBufferGetPixelFormatType(sourceBuffer)
        lock.lock()
        let maxWidth = maxOutputWidth
        let maxHeight = maxOutputHeight
        let hevc = useHEVC
        lock.unlock()

        var outputWidth = sourceWidth
        var outputHeight = sourceHeight
        if maxWidth > 0 && maxHeight > 0 {
            // Interpret the receiver bounds in the phone's current orientation, preserving aspect ratio.
            let boundWidth = sourceWidth >= sourceHeight ? maxWidth : maxHeight
            let boundHeight = sourceWidth >= sourceHeight ? maxHeight : maxWidth
            let scale = min(1.0, min(Double(boundWidth) / Double(sourceWidth), Double(boundHeight) / Double(sourceHeight)))
            outputWidth = max(2, (Int(Double(sourceWidth) * scale) / 2) * 2)
            outputHeight = max(2, (Int(Double(sourceHeight) * scale) / 2) * 2)
        }

        if outputWidth != sourceWidth || outputHeight != sourceHeight {
            var transfer: VTPixelTransferSession?
            guard VTPixelTransferSessionCreate(allocator: kCFAllocatorDefault, pixelTransferSessionOut: &transfer) == noErr,
                  let transfer else { return }
            _ = VTSessionSetProperty(transfer, key: kVTPixelTransferPropertyKey_ScalingMode, value: kVTScalingMode_Letterbox)

            let poolAttributes: [CFString: Any] = [
                kCVPixelBufferPoolMinimumBufferCountKey: 3
            ]
            let bufferAttributes: [CFString: Any] = [
                kCVPixelBufferPixelFormatTypeKey: pixelFormat,
                kCVPixelBufferWidthKey: outputWidth,
                kCVPixelBufferHeightKey: outputHeight,
                kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary
            ]
            var pool: CVPixelBufferPool?
            guard CVPixelBufferPoolCreate(kCFAllocatorDefault, poolAttributes as CFDictionary,
                                          bufferAttributes as CFDictionary, &pool) == kCVReturnSuccess,
                  let pool else {
                VTPixelTransferSessionInvalidate(transfer)
                return
            }
            pixelTransferSession = transfer
            outputBufferPool = pool
        }

        var s: VTCompressionSession?
        let codec = hevc ? kCMVideoCodecType_HEVC : kCMVideoCodecType_H264
        guard VTCompressionSessionCreate(allocator: nil, width: Int32(outputWidth), height: Int32(outputHeight), codecType: codec,
                                         encoderSpecification: nil, imageBufferAttributes: nil, compressedDataAllocator: nil,
                                         outputCallback: nil, refcon: nil, compressionSessionOut: &s) == noErr, let sess = s else {
            if let transfer = pixelTransferSession { VTPixelTransferSessionInvalidate(transfer) }
            pixelTransferSession = nil
            outputBufferPool = nil
            return
        }
        func set(_ k: CFString, _ v: CFTypeRef) { VTSessionSetProperty(sess, key: k, value: v) }
        lock.lock()
        let bitrate = targetBitrate
        let fps = targetFPS
        lock.unlock()
        set(kVTCompressionPropertyKey_RealTime, kCFBooleanTrue)
        set(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse)
        set(kVTCompressionPropertyKey_ProfileLevel, hevc ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_H264_High_AutoLevel)
        set(kVTCompressionPropertyKey_AverageBitRate, bitrate as CFNumber)
        set(kVTCompressionPropertyKey_DataRateLimits, [bitrate * 2 / 8, 1] as CFArray)
        set(kVTCompressionPropertyKey_ExpectedFrameRate, fps as CFNumber)
        set(kVTCompressionPropertyKey_MaxKeyFrameInterval, max(1, fps * 2) as CFNumber)
        VTCompressionSessionPrepareToEncodeFrames(sess)
        session = sess
        inputW = sourceWidth; inputH = sourceHeight
        encW = outputWidth; encH = outputHeight
        configSent = false
        lock.lock(); forceKey = true; lock.unlock()
    }

    private func emit(_ sb: CMSampleBuffer, captureNs: UInt64) {
        defer { lock.lock(); pending -= 1; lock.unlock() }
        guard let fd = CMSampleBufferGetFormatDescription(sb), let bb = CMSampleBufferGetDataBuffer(sb) else { return }
        var isKey = true
        if let arr = CMSampleBufferGetSampleAttachmentsArray(sb, createIfNecessary: false) as? [[CFString: Any]], let a = arr.first {
            isKey = !((a[kCMSampleAttachmentKey_NotSync] as? Bool) ?? false)
        }
        // parameter sets -> Annex B
        var ps = Data(); var nalLen: Int32 = 4; var count = 0
        func getPS(_ i: Int) -> Data? {
            var p: UnsafePointer<UInt8>?; var sz = 0; var cnt = 0; var nl: Int32 = 0
            let r = useHEVC ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(fd, parameterSetIndex: i, parameterSetPointerOut: &p, parameterSetSizeOut: &sz, parameterSetCountOut: &cnt, nalUnitHeaderLengthOut: &nl)
                            : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fd, parameterSetIndex: i, parameterSetPointerOut: &p, parameterSetSizeOut: &sz, parameterSetCountOut: &cnt, nalUnitHeaderLengthOut: &nl)
            guard r == noErr, let pp = p else { return nil }
            count = cnt; nalLen = nl
            return Data(bytes: pp, count: sz)
        }
        let startCode = Data([0, 0, 0, 1])
        if getPS(0) != nil {
            for i in 0..<count { if let d = getPS(i) { ps.append(startCode); ps.append(d) } }
        }
        if isKey && !ps.isEmpty { paramSets = ps }
        if !configSent {
            guard isKey, !paramSets.isEmpty else { lock.lock(); forceKey = true; lock.unlock(); return }  // need a keyframe to announce
            var w = ByteWriter()
            lock.lock()
            let actualCodec = useHEVC ? 2 : 1
            let actualFPSCap = UInt8(max(1, min(120, targetFPS)))
            lock.unlock()
            w.u8(UInt8(actualCodec)); w.u16(UInt16(encW)); w.u16(UInt16(encH)); w.u8(actualFPSCap); w.u8(rotation)
            w.u16(UInt16(paramSets.count)); w.bytes(paramSets)
            send(.videoConfig, payload: w.data)
            configSent = true; sentRotation = rotation
        }
        var total = 0; var ptr: UnsafeMutablePointer<Int8>?
        guard CMBlockBufferGetDataPointer(bb, atOffset: 0, lengthAtOffsetOut: nil, totalLengthOut: &total, dataPointerOut: &ptr) == noErr, let base = ptr else { return }
        var au = Data(useHEVC ? [0, 0, 0, 1, 0x46, 0x01, 0x50] : [0, 0, 0, 1, 0x09, 0xF0])  // access unit delimiter
        if isKey { au.append(paramSets) }
        var off = 0
        let nl = Int(nalLen)
        while off + nl <= total {
            var len = 0
            for i in 0..<nl { len = (len << 8) | Int(UInt8(bitPattern: base[off + i])) }
            off += nl
            guard len > 0, off + len <= total else { break }
            au.append(startCode)
            au.append(Data(bytes: base + off, count: len))
            off += len
        }
        var w = ByteWriter()
        w.u64(captureNs); w.u64(nowNs()); w.u8(isKey ? 1 : 0); w.bytes(au)
        lock.lock(); pending += 1; lock.unlock()
        send(.videoFrame, payload: w.data, counted: true)
    }
}
