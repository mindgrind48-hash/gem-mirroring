# Gem Mirroring — Engineering & Architecture Guide (`AGENTS.md`)

This repository (`gem-mirroring`) is a **standalone, local-only, zero-cloud** iPhone-to-Windows screen mirroring, 4K webcam, recording, and OBS/universal-app virtual camera suite. Do not merge with or depend on `gem-camera`.

---

## 1. Target Hardware, OS & Drivers

- **Host PC:** Windows 11 Pro (x64), NVIDIA RTX 5070 GPU, Samsung Odyssey G5 ultrawide monitor, OBS Studio (supporting both 16:9 landscape and 9:16 vertical `1440×2560` canvases).
- **Phone:** iPhone 17 Pro Max (`2868×1320` display) running **iOS 27.3**.
- **USB Driver on Windows:** Official **Apple Devices** app (`usbmuxd` / Apple Mobile Device Service). No jailbreaks and no third-party kernel driver hacks.
- **No Fake Metrics:** Always report actual delivered resolution, FPS, bitrate, and latency. Never upscale 1080p and label it native 4K.

---

## 2. Shared Wire Protocol (`PROTOCOL.md` — `MCST` v2)

All transports (USB `usbmuxd` and Wi-Fi LAN) share one big-endian binary framing format:

- **24-byte Header (`!4sBBHHHIQ`):**
  1. `magic` (`4B`): `"MCST"` (`0x4D435354`)
  2. `version` (`1B`): `2`
  3. `packet_type` (`1B`):
     - `1`: H.264 Annex-B
     - `2`: HEVC (H.265) Annex-B
     - `3`: PCM Audio (`!IHH` 8-byte subheader: `uint32 sample_rate`, `uint16 channels`, `uint16 bit_depth=16`, followed by interleaved S16LE PCM)
     - `4`: Telemetry JSON (device name, model, iOS version, mode, transport, active mic, active `preferredMicrophoneMode`)
     - `5`: Bidirectional Control JSON (`request_keyframe`, `set_video_config`, `set_camera`, `set_audio`)
     - `6`: Heartbeat
  4. `flags` (`2B` bitfield):
     - Bits `0–1`: Authoritative rotation (`0`=0°, `1`=90° CW, `2`=180°, `3`=90° CCW / 270° CW)
     - Bit `2`: `is_keyframe`
     - Bit `3`: `is_camera_mode`
     - Bit `4`: `mirror_horizontal`
     - Bit `5`: `is_app_audio` (distinguishes app/game audio from iPhone mic audio for independent Windows mixing)
  5. `width` (`2B`)
  6. `height` (`2B`)
  7. `payload_len` (`4B`)
  8. `timestamp_ms` (`8B`)
- **Ports:**
  - TCP `:55555`: iOS `NWListener` for Windows `usbmuxd` USB port forwarding
  - TCP `:55556`: Windows PC LAN listener (iOS outbound Wi-Fi connection)
  - UDP `:55557`: Wi-Fi auto-discovery broadcast / QR pairing
  - HTTP `:18080`: Local OBS Browser/Media Source (`http://127.0.0.1:18080/` and `/stream.mjpg`)

---

## 3. Architecture Rules

### A. iOS App (`ios/`, Swift 5.9+/6 + SwiftUI, iOS 27.3 SDK)
1. **Screen Capture (`ScreenCaptureKit`):**
   - Use `SCContentSharingPicker` (`SCContentSharingPickerConfiguration` with `showsMicrophoneControl` and `showsCameraControl`) and `SCStream`.
   - Do NOT use deprecated `RPSystemBroadcastPickerView`, `RPScreenRecorder`, or `RPVideoSampleOrientationKey` on the primary iOS 27+ path.
   - Declare `UIBackgroundModes`: `screen-capture` and `audio`, plus `NSCameraUsageDescription`, `NSMicrophoneUsageDescription`, `NSLocalNetworkUsageDescription`, and `NSPhotoLibraryAddUsageDescription` in `Info.plist`.
   - Activate `AVAudioSession` in `.playAndRecord` before starting full-display capture so background mic capture stays alive.
   - **Never rotate pixels on-device.** Read orientation from `SCStreamFrameInfo.videoOrientation` (`CGImagePropertyOrientation`), encode raw unrotated `CVPixelBuffer`s via VideoToolbox, and attach the 2-bit rotation code in `flags`.
2. **Hardware Video Encoding (`VideoToolbox`):**
   - `VTCompressionSession` with H.264 / HEVC, `RealTime = true`, `AllowFrameReordering = false` (no B-frames), Annex-B start codes (`0x00000001`), SPS/PPS/(VPS) prefixed on every IDR keyframe, and instant `request_keyframe` handling.
3. **4K/60fps PC Webcam (`AVCaptureSession`):**
   - Lens switching (Wide, Ultra-Wide, Telephoto, Front), smooth zoom, torch, exposure/focus lock, selfie horizontal mirror.
   - Always validate target FPS against `device.activeFormat.videoSupportedFrameRateRanges` before setting `activeVideoMinFrameDuration` / `MaxFrameRate`.
   - Track `UIDevice.current.orientation` ONLY on `@MainActor` (with `beginGeneratingDeviceOrientationNotifications()`) into a thread-safe cached value read by capture delegates.
4. **Pro Audio (3-Mic Selector + Voice Isolation):**
   - Enumerate `AVAudioSession.sharedInstance().availableInputs` and `builtInMic.dataSources` for Bottom/Front/Back + polar pattern selection from both iOS and Windows UI.
   - Support `AVCaptureDevice.MicrophoneMode.voiceIsolation` / `.standard` / `.wideSpectrum`, observe `AVCaptureDevice.preferredMicrophoneMode`, activate VPIO when requested, and invoke `AVCaptureDevice.showSystemUserInterface(.microphoneModes)` when user confirmation is needed.
   - Normalize all outgoing PCM to interleaved 16-bit little-endian (`S16LE`).
5. **Transport & Queues:**
   - Prefer USB (`:55555`) when connected; auto-failover to Wi-Fi (`:55556`).
   - Enable `TCP_NODELAY` and `SO_NOSIGPIPE`.
   - Use bounded `NSLock`-protected send queues that drop stale frames rather than growing latency or RAM.

### B. Windows 11 Pro Receiver (`windows/`, Native C# / .NET 10 x64)
1. **Decode & Single-Pass D3D11 Transform:**
   - Decode H.264/HEVC Annex-B via FFmpeg (`D3D11VA` / `NVDEC` hardware acceleration with clean software fallback).
   - Apply exact `CGImagePropertyOrientation` rotation once in the D3D11 shader/renderer (`.right` = 90° CW, `.left` = 90° CCW / 270° CW), plus live **Auto-Rotate**, **Swap Landscape (90°↔270°)**, manual **0°/90°/180°/270°**, **Flip H**, **Flip V**.
2. **Universal Video Output (`IVideoOutputSink`):**
   - **Native Virtual Camera (`MFCreateVirtualCamera`):** 64-bit COM Media Source DLL accessible to Windows 11 Frame Server (`Local Service` / `Local System`), serving `NV12` + `RGB32` over shared D3D11 texture/IPC. One-click Admin `regsvr32` register/unregister PowerShell scripts.
   - **Borderless OBS Window:** Chrome-free window titled `GemMirroring OBS Feed`, selectable background (`Black`, `#00FF00`, `#FF00FF`), Always-on-Top, presets including `1920×1080`, `1080×1920`, `1440×2560`, `2560×1440`, `3840×2160`.
   - **HTTP MJPEG Server:** `http://127.0.0.1:18080/` and `/stream.mjpg`.
   - **Spout2 / NDI extensibility:** Clean `IVideoOutputSink` interface.
3. **Audio, Recording & Multi-Device:**
   - Dual WASAPI mixer (App/Game Audio vs iPhone Mic Audio), output device selector, `0–1000 ms` delay calibration, and built-in Bluetooth A2DP workaround guide.
   - Unlimited local MP4 recording (fixed canvas, handles mid-record portrait↔landscape rotation safely) & instant PNG screenshots.
   - Concurrent multi-device wall (scaled to 128 sockets) with tiled grid & double-click focus.
   - In-app Bluetooth HID + AssistiveTouch setup guide (honest about iOS touch-injection limits).

---

## 4. GitHub Actions CI/CD Rules (`.github/workflows/`)

- **iOS (`build-ios-ipa.yml`):**
  - Runs on `runs-on: macos-26-intel` (Xcode 26.6 / iOS 26.5 SDK; `xcode-27` queued out at 15m on this account) with `deploymentTarget: iOS: "26.0"` (forward-compatible with iPhone 17 Pro Max iOS 27.3).
  - Run `xcodegen generate --spec project.yml`.
  - **CRITICAL XcodeGen Safeguard:** Always set `GENERATE_INFOPLIST_FILE: NO`, `INFOPLIST_FILE`, and `CODE_SIGN_ENTITLEMENTS` under `settings.base` — NEVER use `info:` or `entitlements:` `properties:` overrides that overwrite tracked plists/entitlements. Immediately run `git diff --exit-code` after `xcodegen` to prove tracked plists/entitlements were untouched.
  - Build unsigned Release `.ipa` (`CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY=""`) and upload artifact `GemMirroring-unsigned.ipa`.
- **Windows (`build-windows-exe.yml`):**
  - MUST run on `runs-on: windows-latest` with .NET 10 SDK (and MSVC/CMake for native D3D11 + MF VirtualCam COM DLL).
  - Run automated unit tests FIRST (protocol pack/unpack, rotation matrices `0°/90°CW/180°/90°CCW/swap_landscape`, PCM audio normalization, fixed-canvas aspect math).
  - Publish self-contained `win-x64` `.exe` + virtual camera registration scripts and upload artifact `GemMirroring-Windows-x64`.

---

## 5. Verification Commands

### Windows (.NET 10 & Native)
```powershell
# Run .NET unit tests (protocol, rotation matrices, audio normalization, canvas math)
dotnet test windows/GemMirroring.sln -c Release --verbosity normal

# Publish self-contained win-x64 .exe
dotnet publish windows/GemMirroring.UI/GemMirroring.UI.csproj -c Release -r win-x64 --self-contained true -o dist/GemMirroring-win-x64

# Build Native C++ D3D11/FFmpeg & VirtualCam COM DLL (on Windows with MSVC + CMake + FFmpeg)
cmake -S windows/GemMirroring.Native -B build/native -A x64
cmake --build build/native --config Release
cmake -S windows/GemMirroring.VirtualCam -B build/vcam -A x64
cmake --build build/vcam --config Release
```

### iOS (macOS `xcode-27` CI Runner)
```bash
# Swift package protocol tests
cd ios/Shared && swift test

# Generate Xcode project without mutating tracked Info.plist / entitlements
cd ios && xcodegen generate --spec project.yml
git diff --exit-code -- GemMirroring/Info.plist GemMirroring/GemMirroring.entitlements

# Build unsigned Release .ipa
xcodebuild archive -project GemMirroring.xcodeproj -scheme GemMirroring \
  -configuration Release -sdk iphoneos -destination 'generic/platform=iOS' \
  -archivePath build/GemMirroring.xcarchive \
  CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY=""
```
