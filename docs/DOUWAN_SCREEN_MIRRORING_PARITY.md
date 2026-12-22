# DouWan Screen Mirroring feature parity (scope only: screen mirroring)

Reference: https://www.douwan.video/en/ — the **DouWan** Screen Mirroring product only.
Explicitly excluded: **DouWan Camera** (phone camera capture, camera/lens switching, phone camera webcam features).

This is a parity target and engineering backlog, not a claim that every feature is implemented. Do not copy DouWan binaries, source code, branding, artwork, or proprietary protocol. Implement independent Gem Mirroring functionality.

## Feature inventory

| Screen-mirroring feature described by DouWan | Current ReplayKit port | Work required / constraints |
|---|---|---|
| iPhone/iPad screen mirroring | Implemented for Wi-Fi/LAN | Preserve ReplayKit Broadcast Upload Extension. Real-device regression testing required. |
| Android phone/tablet screen mirroring | Not implemented | Separate Android sender using MediaProjection + MediaCodec; Windows receiver must share the protocol. |
| Windows receiver | Implemented | Add polished controls, settings and setup diagnostics. |
| macOS receiver | Not implemented | Separate receiver target; not part of the first Windows milestone. |
| Wireless mirroring / automatic discovery | Implemented | Bonjour on same LAN; improve multiple-PC selection and reconnect UX. |
| USB wired mirroring | Not implemented | Investigate Windows Apple-device drivers/usbmuxd and a reliable iOS-to-PC tunnel. Do not claim a normal USB cable automatically provides an IP link. |
| Hybrid USB + Wi-Fi with fallback | Not implemented | Add connection manager, link health checks, handover and duplicate-frame suppression after USB and Wi-Fi transports work separately. |
| Plug & Play | Partial | Wi-Fi currently requires the receiver to be running on the same LAN; wired setup/driver checks remain. |
| 2K / 4K output | Not guaranteed | Preserve the real source resolution and report actual dimensions; never upscale and label as native 4K. Verify iPhone capture dimensions and PC decoder limits. |
| 60 FPS | Targeted, not measured on this port | Existing sender config advertises 60 FPS. Measure actual capture/receive/present rates and thermal behaviour. |
| 120 FPS | Not supported/verified | ReplayKit source currently configures 60 FPS. Do not advertise 120 FPS without a verified capture path on the target iPhone. |
| Low latency (marketing claim under 100 ms for wired) | Not measured | Add end-to-end timing and test wired and Wi-Fi separately. Do not promise the competitor's figure. |
| Hardware H.264 / HEVC encoding | Implemented in sender code | Current Windows handshake tends to choose H.264 first; add explicit codec capability/preference negotiation and test H.265. |
| Video rotator | Implemented as keyboard shortcut (R) | Expose in a visible control bar and settings. |
| Crop / fit / stretch / original display modes | Implemented as keyboard shortcut (M) | Expose visible controls and add persistent crop-region selection if required. |
| Play and record simultaneously | Basic stream recording exists | Current F9 writes raw H.264/HEVC elementary streams; add MP4/MKV container recording, file naming, elapsed-time display and error handling. |
| Charge while casting | Hardware behaviour, not implemented in software | USB charging is possible only when the chosen cable/port provides power; app must not promise charging speed. |
| Hideable control bar | Not implemented | Add controls with hide/show toggle and keyboard shortcut. |
| Multi-device mirroring | Not implemented; receiver accepts one connection at a time | Refactor to independent per-device session, decoder, renderer and recorder. Start with 2 devices and load-test before increasing. |
| Remote phone control with mouse/keyboard | Not implemented | Windows Bluetooth HID peripheral mode is one possible iOS path; require pairing, explicit enablement and compatible Bluetooth hardware. iOS does not expose unrestricted third-party remote-touch APIs. |
| Android keyboard/mouse gaming control | Not implemented | Separate Android input/ADB or accessibility approach; Android-only support must be designed and permissioned explicitly. |
| Screen mirroring as virtual webcam for OBS/Zoom/Discord | Not implemented | Implement a Windows Media Foundation virtual camera that publishes the mirrored screen. This is **not** a phone-camera feature. |
| No USB debugging (Android) | N/A for iOS; Android not implemented | Android design should use MediaProjection without requiring USB debugging for wireless mirroring. |
| Free/VIP recording time and watermark limits | Not planned as a paid clone | Gem Mirroring should choose its own licensing; do not copy DouWan's subscription prices, limits or watermark policy. |

## Implementation order

### Stage A — stable Windows receiver UX
1. Visible/hideable control bar.
2. Visible rotate, fit/crop/stretch/original, fullscreen and record controls.
3. Recording in a standard video container with elapsed time and safe stop/finalize.
4. Settings and diagnostics for network address, codec, dimensions, FPS, bitrate, drops and connection state.

### Stage B — robust stream and quality
1. H.264/HEVC negotiation and receiver compatibility checks.
2. Measure native resolution, real FPS and end-to-end latency on the target iPhone.
3. Resolution/FPS controls only for modes the device and ReplayKit actually deliver.
4. Audio capture/transport/playback if available through the supported iOS broadcast APIs.

### Stage C — connection modes
1. USB transport proof-of-concept on Windows with an iPhone connected and trusted.
2. Explicit USB mode, then Wi-Fi mode, then hybrid failover.
3. Recover cleanly from cable removal, network changes, phone lock and broadcast stop.

### Stage D — multiple devices and virtual camera
1. Two independent iPhone sessions with separate windows.
2. Test at 2 devices, then evaluate 10; do not claim 128 until hardware and resource tests support it.
3. Media Foundation virtual camera output sourced from the mirrored screen.

### Stage E — additional platform/input support
1. Bluetooth HID remote control for iOS, with a capability check and explicit opt-in.
2. Android MediaProjection sender, H.264/HEVC MediaCodec output, no USB-debug requirement for wireless mode.
3. macOS receiver only if it remains within project scope.

## Verification rules

- The current reference ReplayKit code compiles and packages on an Intel `macos-26` runner using Xcode 26.6 / iOS 26.5 SDK; the owner reports it works on the iPhone 17 Pro Max / iOS 27.3.
- This port's iOS and Windows CI builds pass, but its own physical-device end-to-end test is still pending.
- A build passing does not prove transport, audio, USB, input control, multiple devices, or virtual camera behaviour.
- Every stage must have unit/integration tests and a truthful verification entry in `docs/TEST_REPORT.md`.
