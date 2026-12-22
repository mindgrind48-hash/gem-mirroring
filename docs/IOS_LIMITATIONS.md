# iOS 27.3 Platform Limitations & Mitigations

Gem Mirroring uses only public Apple SDKs (`ScreenCaptureKit`, `VideoToolbox`, `AVFoundation`, `Network`, `AudioToolbox`).

1. **Pure iOS 27+ `ScreenCaptureKit`:** Replaced deprecated ReplayKit Broadcast Extensions (`RPBroadcastSampleHandler`) with in-process `SCContentSharingPicker` + `SCStream` (`UIBackgroundModes`: `screen-capture` and `audio`). This eliminates the 50 MB Jetsam RAM ceiling and uses only 1 App ID slot for sideloading.
2. **Voice Isolation System Prompt:** iOS does not allow third-party apps to silently force system-wide Voice Isolation without user interaction. Gem Mirroring observes `AVCaptureDevice.preferredMicrophoneMode` and opens Apple's official UI via `AVCaptureDevice.showSystemUserInterface(.microphoneModes)` (**"Open Mic Mode Prompt on iPhone"**).
3. **BGMI / CODM / Free Fire VoIP Routing:** In-game squad chat switches `AVAudioSession` into voice-chat routing, which may change sample rates or duck app audio. Windows includes a dual WASAPI mixer (`0–1000 ms` delay calibration) plus a **Bluetooth A2DP Audio Receiver** guide for tournament streaming setups.
4. **No Simultaneous Background Camera + Foreground Game on One iPhone:** iOS interrupts `AVCaptureSession` when backgrounded (`videoDeviceNotAvailableInBackground`). Screen Mirroring and 4K Webcam are therefore separate modes on a single device.
5. **No Arbitrary Touch Injection:** Third-party apps cannot inject system touches through `ScreenCaptureKit`. Use Bluetooth HID + iOS **AssistiveTouch** for pointer/keyboard control.
6. **DRM Blanking:** FairPlay-protected streams and secure text fields are blanked by iOS automatically.
