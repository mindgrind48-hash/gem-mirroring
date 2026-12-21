# iOS 27.3 Platform Limitations & Engineering Mitigations

Gem Mirroring strictly uses public Apple SDKs and never relies on private APIs, undocumented entitlements, or jailbreaks. The following iOS platform rules govern design decisions on the **iPhone 17 Pro Max (iOS 27.3)**.

## 1. ReplayKit Deprecation vs. ScreenCaptureKit on iOS 27+

* **Platform Fact:** Starting in **iOS 27.0**, Apple officially deprecated `RPBroadcastSampleHandler`, `RPBroadcastController`, `RPSystemBroadcastPickerView`, and `RPScreenRecorder` in favor of **ScreenCaptureKit** (`SCStream`, `SCContentSharingPicker`) running in-process with `UIBackgroundModes` (`screen-capture` and `audio`).
* **Why This Matters:**
  * Legacy ReplayKit Broadcast Upload Extensions suffer from a hard **50 MB RAM ceiling** (OS Jetsam kills the extension immediately if exceeded) and require cross-process IPC or standalone networking inside the extension.
  * In-process `ScreenCaptureKit` uses the main application's memory budget and eliminates IPC hops.
* **Gem Mirroring Strategy:** Milestone 1 scaffolds the `BroadcastUploadExtension` target as specified (ensuring Control Center broadcast support and fallback compatibility) while architecting the shared capture/protocol layer so Milestone 3 can benchmark and adopt `ScreenCaptureKit` on iOS 27.3 if BGMI audio passes validation.

## 2. Capture Resolution & Frame Rate Ceilings

* `ReplayKit` does not allow apps to force arbitrary native ProMotion 120 Hz or raw 4K output buffers; the OS controls delivered sample buffer dimensions and cadence based on thermal and memory state.
* Gem Mirroring reads the exact `CVPixelBufferGetWidth` / `CVPixelBufferGetHeight` and presentation timestamps delivered by iOS and reports them honestly in Windows diagnostics. Lower-resolution captures are never upscaled and advertised as native 4K.

## 3. BGMI & In-Game Voice Chat Audio Behavior

* iOS delivers application audio (`audioApp`) and microphone audio (`audioMic`) as separate streams, subject to user authorization in the system capture picker.
* When BGMI activates squad voice chat, the game switches `AVAudioSession` into a bidirectional voice-chat category. iOS may:
  1. Change sample rate/channel layout mid-stream (e.g., 48 kHz stereo to 16/24 kHz mono).
  2. Duck game volume or preempt microphone capture from the mirroring pipeline.
* **Mitigation:** Gem Mirroring dynamically detects `CMAudioFormatDescription` format transitions, resamples cleanly to 48 kHz stereo on Windows, and provides independent App/Mic gain + delay controls. For tournament-grade BGMI streaming, keeping squad mic on the PC headset/OBS while capturing clean game audio remains the most reliable fallback if iOS preempts `audioMic`.

## 4. Protected Content (DRM) & Privacy Blanking

* FairPlay-protected video streams (Netflix, Apple TV+, Prime Video) and secure password fields are automatically blanked or muted by iOS. No public API can override this behavior.

## 5. No Simultaneous Background Camera + Foreground Game Capture

* iOS terminates or interrupts `AVCaptureSession` with `AVCaptureSession.InterruptionReason.videoDeviceNotAvailableInBackground` whenever the camera app leaves the foreground.
* Therefore, on a **single iPhone**, Screen Mirroring (with BGMI in foreground) and Phone Camera Studio (`AVFoundation`) are mutually exclusive operational modes. Using both simultaneously in OBS requires two devices (e.g., iPhone mirroring BGMI + separate webcam/second phone).

## 6. No Arbitrary PC Mouse/Keyboard Control of iOS Games

* Unlike Android (`ADB` input injection / Accessibility Services), iOS provides **no public API** to inject simulated taps, swipes, or keystrokes into BGMI or other third-party apps.
* Gem Mirroring will not ship fake mouse/keyboard controls. Legitimate iOS-supported remote actions (camera lens switching, bitrate/codec changes, foreground clipboard sync, recording/screenshot triggers) are implemented natively over the `GEMM v1` control channel.

## 7. Screen Lock & Background Execution

* Locking the iPhone pauses or terminates screen broadcasting and interrupts camera capture. During Phone Camera Studio sessions, `UIApplication.shared.isIdleTimerDisabled = true` is set while streaming to prevent auto-lock.
