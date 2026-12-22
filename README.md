# Gem Mirroring — Local iPhone-to-Windows 4K Mirroring, Webcam & OBS Studio Suite

**Gem Mirroring** is a standalone, zero-cloud, local-only suite for streaming an iPhone 17 Pro Max (**iOS 27.3**) over **USB (`usbmuxd`)** or **LAN Wi-Fi** into **Windows 11 Pro (x64, RTX 5070)** and **OBS Studio**.

---

## Core Features

### iOS 27.3 App (`ios/`, Swift 6 + SwiftUI)
- **Full-Display Screen Mirroring (`ScreenCaptureKit`):** Uses `SCContentSharingPicker` + `SCStream` with `UIBackgroundModes` (`screen-capture`, `audio`) and `AVAudioSession.playAndRecord` — no deprecated ReplayKit extension and no 50 MB RAM wall.
- **Zero On-Device Rotation:** Reads `SCStreamFrameInfo.videoOrientation` (`CGImagePropertyOrientation`) and tags the 2-bit rotation in the `MCST` v2 header; Windows rotates once in the D3D11 pixel shader.
- **4K/60fps PC Webcam Mode (`AVCaptureSession`):** Dedicated tab supporting Wide, Ultra-Wide, Telephoto, and Front lenses, smooth zoom, torch, exposure/focus lock, selfie mirror, validated `videoSupportedFrameRateRanges`, and main-thread-cached `UIDevice.current.orientation`.
- **Pro Audio (3-Mic Selector + Voice Isolation):** Enumerates Bottom / Front / Back microphones + polar patterns, observes `AVCaptureDevice.preferredMicrophoneMode` (`voiceIsolation`, `wideSpectrum`, `standard`), provides **"Open Mic Mode Prompt on iPhone"** (`AVCaptureDevice.showSystemUserInterface(.microphoneModes)`), and normalizes all PCM to interleaved S16LE.
- **VideoToolbox Hardware Encoding:** Real-time H.264 / HEVC (`AllowFrameReordering = false`), Annex-B with SPS/PPS/(VPS) prefixed on every IDR keyframe, `720p`/`1080p`/`2K`/`4K`/`native`, `30`/`60`/`120` FPS, `2–50` Mbps.
- **Hybrid USB + Wi-Fi Transport:** USB listener on TCP `:55555` (`usbmuxd`), Wi-Fi outbound `:55556` (UDP `:55557` discovery + QR scanner), automatic USB priority with seamless Wi-Fi failover.

### Windows 11 Pro Suite (`windows/`, .NET 10 WPF + D3D11 + FFmpeg 8.1 + MF Virtual Camera)
- **GPU Decode & Single-Pass Transform:** FFmpeg `D3D11VA` / `NVDEC` decode with software fallback + HLSL shader rotation (`0°`, `90° CW`, `180°`, `90° CCW`), **Auto-Rotate**, **Swap 90°↔270°**, **Flip H/V**, **Fit/Fill/Stretch/Original**.
- **Universal OBS / App Outputs (`IVideoOutputSink`):**
  1. **Native Windows 11 Virtual Camera (`Gem Mirroring Camera`):** Zero-ATL COM Media Source (`MFCreateVirtualCamera`) serving `NV12` + `RGB32` with both GPU (`IMFDXGIDeviceManager`) and CPU fallback.
  2. **Borderless Pop-Out (`GemMirroring OBS Feed`):** Chrome-free D3D11 window with `Black`, `Chroma Green (#00FF00)`, and `Magenta (#FF00FF)` backgrounds, Always-on-Top, and presets (`1920×1080`, `1080×1920`, `1440×2560`, `2560×1440`, `3840×2160`).
  3. **Local HTTP MJPEG (`http://127.0.0.1:18080/` & `/stream.mjpg`):** Zero-black-screen OBS Browser Source / Media Source.
- **Dual WASAPI Audio Mixer:** Separate App/Game Audio & iPhone Mic sliders + mute, output device selector, and `0–1000 ms` delay calibration.
- **Fixed-Canvas MP4 Recording & PNG Screenshots:** NVENC/MF MP4 recording safe across mid-record portrait↔landscape orientation switches.
- **Multi-Device Wall:** Supports up to 128 concurrent sockets with device wall list & focus switching.

---

## Documentation
- [`PROTOCOL.md`](PROTOCOL.md) — `MCST` v2 24-byte wire protocol & control JSON spec
- [`AGENTS.md`](AGENTS.md) — Architecture guardrails, CI runner constraints, and verification commands
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — End-to-end pipeline diagram
- [`docs/WINDOWS_BUILD.md`](docs/WINDOWS_BUILD.md) — Local Windows build, Virtual Camera registration, and OBS setup
- [`docs/IOS_LIMITATIONS.md`](docs/IOS_LIMITATIONS.md) — iOS 27 platform rules and BGMI audio notes
- [`docs/KNOWN_LIMITATIONS.md`](docs/KNOWN_LIMITATIONS.md) — Platform & hardware caveats
