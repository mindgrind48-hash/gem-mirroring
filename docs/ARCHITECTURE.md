# Gem Mirroring — System Architecture

## 1. Architectural Principles

1. **Public APIs Only:** Zero private Apple frameworks, zero jailbreak dependencies, and zero kernel-mode Windows driver hacks.
2. **Hardware-Aligned Zero-Copy Media Path:** Keep video frames in GPU memory from NVIDIA NVDEC decoding through Direct3D 11 transforms (rotate/crop/zoom) into WinUI 3 display, NVIDIA NVENC recording, and Windows Virtual Camera output.
3. **Bounded Queues & Backpressure:** Every stage between capture, encoding, transport, decoding, and recording enforces fixed upper bounds on queued frames so memory stays flat during multi-hour BGMI sessions.
4. **Strict Mode Separation:** Screen Mirroring and Phone Camera Studio operate as independent capture modules sharing only the `GEMM v1` transport and authentication layer.
5. **Local-Only Security:** Pairing, authentication, and encrypted transport happen strictly over USB or local Wi-Fi without cloud relay servers.

## 2. End-to-End Component Diagram

~~~text
+-------------------------------------------------------------------+
| iPhone 17 Pro Max (iOS 27.3)                                      |
|                                                                   |
|  [Mode A: Screen Mirroring]          [Mode B: Phone Camera Studio]|
|   - Primary (iOS 27+):                - AVFoundation Capture      |
|     ScreenCaptureKit (SCStream)         (Front/Rear/All Lenses)   |
|   - Fallback / Control Center:        - AVAudioEngine / Mic       |
|     ReplayKit Broadcast Extension                                 |
|                \                         /                        |
|                 v                       v                         |
|           [VideoToolbox VTCompressionSession]                     |
|           (H.264 / HEVC, RealTime=true, Zero B-frames)            |
|                         |                                         |
|                         v                                         |
|           [GEMM v1 Packetizer & Bounded Send Queue]               |
|               /                              \                    |
|     [USB Loopback TCP]               [Wi-Fi TLS 1.3 + UDP]        |
|    (NWListener 127.0.0.1)         (Bonjour + Platform Crypto)     |
+--------------|----------------------------------|-----------------+
               | USB-C (usbmuxd tunnel)           | Local LAN
+--------------|----------------------------------|-----------------+
| Windows 11 Pro (Ryzen 9 9900X3D + RTX 5070 + 32 GB DDR5)          |
|                                                                   |
|  [GemMirroring.Networking (C#)] + [usbmuxd Client (C++20)]        |
|   - Discovery, TLS 1.3 Pairing, Hybrid Failover State Machine     |
|                         |                                         |
|                         v                                         |
|  [GemMirroring.Native (C++20 Media Engine)]                       |
|   - Demuxer & Bounded Jitter Buffer (1-2 frames low-latency mode) |
|   - Hardware Decode: NVDEC (D3D11VA -> ID3D11Texture2D)           |
|   - GPU Graph: D3D11 HLSL (NV12->BGRA, Rotate, Crop, Zoom)        |
|   - Recorder: RTX 5070 NVENC -> MP4 (x264/x265 CPU fallback)      |
|   - Audio: WASAPI IAudioClient3 Shared Low-Latency Mixer          |
|       |                         |                       |         |
|       v                         v                       v         |
|  [WinUI 3 Studio UI]   [MF Virtual Camera COM]    [OBS / Discord] |
|  (SwapChainPanel)      (MFCreateVirtualCamera)    (Webcam / Audio)|
+-------------------------------------------------------------------+
~~~

## 3. Capture Architecture Details

### 3.1 Screen Mirroring Dual-Path Strategy (iOS 27.3)
* **Primary Candidate (iOS 27.0+): `ScreenCaptureKit` (`SCStream` + `SCContentSharingPicker`)**
  * Runs in-process inside `GemMirroring` using `UIBackgroundModes`: `screen-capture` and `audio`.
  * Eliminates the legacy 50 MB extension memory wall and cross-process IPC overhead.
  * Must be prototyped on iOS 27.3 specifically with BGMI game + squad voice audio to confirm zero-PCM audio bugs reported in early iOS 27.0 builds do not affect gameplay.
* **Compatibility & Control Center Path: `ReplayKit` (`RPBroadcastSampleHandler`)**
  * Kept as a separate `BroadcastUploadExtension` target for Control Center broadcast triggers and as a verified fallback if `ScreenCaptureKit` exhibits game-audio quirks.
  * Strictly constrained below 50 MB RAM: no SwiftUI, no intermediate UIImage/CIImage allocations, direct `CVPixelBuffer` submission to `VTCompressionSession`, and drop-oldest backpressure.

### 3.2 Phone Camera Studio (`AVFoundation`)
* Operates completely independently from screen capture inside the foreground `GemMirroring` app.
* Enumerates physical `AVCaptureDevice` lenses (Front TrueDepth, Rear Ultra Wide, Rear Wide, Rear Telephoto) and advertises only runtime-validated `(width, height, fps)` formats in the `GEMM v1` capabilities payload.

## 4. Transport & Hybrid Failover Architecture

* **USB Transport:** iOS listens on `127.0.0.1` via `NWListener` (public `Network.framework`). Windows discovers the iPhone via Apple Mobile Device Service (`usbmuxd` TCP port `27015` on `127.0.0.1`) and opens a multiplexed tunnel directly to the iPhone loopback port. No Wi-Fi is required.
* **Wi-Fi Transport:** Bonjour (`_gemmirror._tcp.`) discovery plus manual IP entry. Control channel uses TLS 1.3 over TCP; media channel supports TLS/TCP (reliable LAN) or DTLS-encrypted UDP with lightweight NACK/PLI recovery (low-latency gaming mode).
* **Hybrid Transport:** Both transports authenticate against the same `sessionId`. When USB attaches during a Wi-Fi session, Windows brings up the USB channel, requests an IDR keyframe, switches rendering cleanly on the first decoded USB IDR frame, and closes the Wi-Fi media path. When USB drops, Windows automatically triggers Wi-Fi failover if a paired LAN endpoint is reachable while keeping any active MP4 recording file intact.

## 5. Windows Native & UI Separation

* **WinUI 3 (`GemMirroring.UI`):** Handles navigation, dashboard, session management, settings, audio mixer UI, recording library, and diagnostics display. Never performs frame decoding or audio mixing on the .NET GC heap.
* **Native C++20 Engine (`GemMirroring.Native`):** Exposes a clean C ABI to C# for session creation, frame ingestion, D3D11 SwapChain rendering, NVENC recording, WASAPI mixing, and per-frame telemetry counters.
* **Virtual Camera (`GemMirroring.VirtualCam`):** Dedicated COM DLL registered for Windows 11 `MFCreateVirtualCamera`. Receives processed frames from `GemMirroring.Native` over a bounded shared-memory/DXGI ring buffer and delivers them to OBS Studio, Discord, and Zoom.

## 6. Multi-Device Isolation

Each connected iPhone maps to an independent `DeviceSession` containing its own transport state machine, NVDEC decoder instance, D3D11 render target, WASAPI mixer channel, and optional recorder. Failure or disconnect of one device never interrupts another session.

## 7. Security & Cryptography Architecture

Gem Mirroring **does not implement custom cryptography**:
* **iOS:** Apple `Network.framework` (`NWProtocolTLS`, TLS 1.3), `Security.framework` (Keychain Services), and `CryptoKit` (SHA-256 certificate fingerprints, HMAC/HKDF session binding).
* **Windows:** Windows Schannel / `.NET SslStream` (TLS 1.3), OpenSSL 3.x (DTLS 1.2+/1.3 for UDP media), and Windows DPAPI / Credential Manager for paired device keys.
