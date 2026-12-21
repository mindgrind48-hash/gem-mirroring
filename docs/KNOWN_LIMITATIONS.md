# Known Limitations

This ledger documents both **permanent platform limitations** and **current Milestone 1 scope boundaries**.

## Permanent Platform Limitations (iOS & Windows)
1. **No Arbitrary Touch/Keyboard Control on iOS:** iOS prohibits third-party apps from injecting touch or keystroke events into games such as BGMI.
2. **No Simultaneous Foreground Game Mirroring + Background Camera Streaming on One iPhone:** iOS interrupts `AVCaptureSession` in the background (`videoDeviceNotAvailableInBackground`).
3. **DRM Content Blanking:** FairPlay-protected video and secure text input fields are blanked/silenced by iOS.
4. **No Fake Resolution or Frame-Rate Claims:** Screen mirroring resolution and FPS are bounded by what iOS `ScreenCaptureKit`/`ReplayKit` actually emits; Gem Mirroring will not upscale 1080p buffers and report them as 4K.
5. **No Native Xcode Builds on Windows:** iOS `.ipa` builds require macOS (GitHub Actions macOS runner, cloud Mac, or local Mac).
6. **Virtual Camera Admin Registration:** One-time Administrator elevation is required to register/unregister the COM CLSID backing `MFCreateVirtualCamera`.
7. **Consumer GPU Concurrent NVENC Limit:** Multi-device simultaneous hardware recording is bounded by the RTX 5070 driver's concurrent NVENC session ceiling; overflow sessions fall back to Ryzen 9 9900X3D CPU encoding.

## Milestone 1 Scope Limitations (Pending Upcoming Milestones)
* Video capture (`ScreenCaptureKit` / `ReplayKit` / `AVFoundation`) is **not yet implemented** (Milestones 3 & 7).
* USB (`usbmuxd`) and Wi-Fi (Bonjour/TLS/UDP) transports are **not yet implemented** (Milestone 4).
* D3D11 NVDEC renderer, NVENC MP4 recorder, and WASAPI audio mixer are **not yet implemented** (Milestones 2 & 5).
* `MFCreateVirtualCamera` COM media source streaming is **not yet implemented** (Milestone 6).
* No installable `.exe` or `.ipa` binaries exist in Milestone 1.
