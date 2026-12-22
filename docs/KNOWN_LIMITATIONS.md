# Known Limitations

1. **No Arbitrary Touch/Keyboard Injection on iOS:** Use Bluetooth HID + iOS AssistiveTouch for cursor/keyboard navigation.
2. **Single-iPhone Camera/Screen Mutual Exclusion:** `AVCaptureSession` pauses in the background; running both simultaneously in OBS requires two devices.
3. **DRM Content Blanking:** FairPlay video and password fields are blanked by iOS.
4. **Honest Resolution & FPS Reporting:** Reported resolution, FPS, and bitrate reflect actual delivered `SCStream` / `AVCaptureSession` frames (no fake 4K upscaling claims).
5. **macOS Required for iOS Builds:** `.ipa` compilation uses GitHub Actions `xcode-27` (`ios/project.yml`).
6. **Virtual Camera Admin Registration:** One-time Administrator elevation (`Register-VirtualCam.ps1`) is required to copy `GemMirroring.VirtualCam.dll` into `C:\Program Files\GemMirroring\VirtualCam\` and register its HKLM CLSID.
7. **NVIDIA LGPL FFmpeg Recording:** Uses `h264_nvenc` (RTX 5070) or `h264_mf` / `mpeg4` fallback rather than GPL `libx264`.
