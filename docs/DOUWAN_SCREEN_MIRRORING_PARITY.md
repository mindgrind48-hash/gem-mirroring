# Screen Mirroring Feature Parity Plan

**Reference:** DouWan's *Plug and Play Screen Mirroring for Your Phone* product only.
**Excluded:** The separate *DouWan Camera — Use Your Phone as a 4K Camera for Your PC* product. We are not adding phone-camera capture, lens switching, beauty effects, or camera-device streaming.

Official references checked:
- https://www.douwan.video/en/
- https://www.douwan.video/faq.html
- https://www.douwan.video/release-en.html
- https://www.douwan.video/gpu_en.html

The reference website's marketing claims are not performance acceptance tests. Gem Mirroring must report measured output resolution, frame rate, latency, dropped frames, codec, and decoder mode; it must never label 4K/120 FPS or under-100 ms as achieved unless a repeatable test proves it.

## Scope

Primary target for this repository: **iPhone/iPad (including iPhone 17 Pro Max on iOS 27.3) to Windows 11 x64**.
Android sender and macOS receiver are separate platform ports; they are listed as expansion work, not silently implied by the iOS/Windows build.

## Feature inventory

| DouWan screen-mirroring feature | Current state in ReplayKit baseline | Implementation / acceptance target |
|---|---|---|
| Plug-and-play wireless discovery | Implemented | Bonjour discovery on the same LAN; connection errors and reconnect status must be visible. |
| USB wired mirroring | Implemented as a prototype: ReplayKit extension NWListener on device TCP 5005; Windows auto-starts bundled iproxy to localhost 5505; depends on Apple Mobile Device Service | Physical validation still required on the target iPhone/Windows PC/cable. |
| Automatic wired/wireless hybrid mode | USB and Bonjour Wi-Fi run together; an arriving USB connection replaces Wi-Fi; Wi-Fi discovery remains live for fallback | Test USB insertion/removal and repeated switching on hardware; there is one active display session at present. |
| H.264 mirroring | Implemented | Preserve VideoToolbox H.264 path and cross-language framing tests. |
| H.265/HEVC mirroring | Implemented in sender/receiver; Windows Codec menu can prefer HEVC | Negotiate capability and test on the target iPhone and Windows decoder. The reference changelog says HEVC wireless support was added for newer devices. |
| Resolution controls (native / 1080p / 1440p / 2K / 4K where genuinely possible) | Windows Resolution menu sends maximum dimensions; iOS VideoToolbox pixel-transfer downscales with aspect ratio preserved and no upscaling. iOS build passed at the downscale-code commit. | Verify actual dimensions/quality on target device; 4K is a cap and the phone source may be smaller. |
| Frame-rate controls (30 / 60 / 120 where supported) | Windows Quality menu negotiates 30/60/120 FPS caps with the iPhone encoder | Verify delivered FPS on hardware; 120 is a requested cap only and depends on what ReplayKit actually supplies. |
| Low-latency mode | Receiver menu/`L` toggle selects a 3-frame queue; smoothness mode selects 8 frames. Sender avoids B-frame reordering and bounds outstanding frames; 8/20/40 Mbps presets available. | Adaptive bitrate and measured end-to-end latency remain; physical latency benchmarks are pending. |
| Simultaneous play, record and charge | Recording menu/F9 and MP4 remux path added; raw fallback retained. Wired charging remains unavailable until USB mirroring exists | Verify MP4 playback on real streams. Wired mirroring must be implemented before charging-while-casting can be claimed. |
| Video rotation | Keyboard shortcut and visible View menu | Persist per-device preference. |
| Crop / fit / stretch / original / zoom | Keyboard shortcuts and visible View menu | Persist per-device preferences. |
| Hidden control bar | Hide/show receiver menu bar via H and View menu | Validate usability in real receiver session. |
| Control iPhone from PC | Not implemented | Investigate the documented Bluetooth peripheral route. Show explicit compatibility status; do not fake touch injection where iOS blocks it. |
| Keyboard/mouse mobile gaming | DouWan lists this for Android wired only | Not part of the iPhone implementation. Android sender/control support requires a separate Android port. |
| Multi-device mirroring | Implemented in code as up to two isolated receiver child processes/windows; Windows compile and two-device hardware test pending | Each phone has its own decoder, window, audio queue and recording filename. Verify two simultaneous streams and resource use before marking integration-tested. The reference plan comparison says 2 Free / 10 VIP; use 2 as the first verified target. |
| Mirrored-screen virtual webcam for OBS / Zoom / Discord | OBS Window Capture → OBS Virtual Camera workflow and in-app Help instructions added; native Gem Windows virtual-camera driver not implemented | The OBS path publishes the mirrored receiver window (not the phone camera). A native Media Foundation virtual-camera driver remains a later task. |
| Audio to PC | ReplayKit app-audio PCM frames and Windows WASAPI playback added; Windows compile passed. Audio menu/A mute control. | Latest iOS audio-source compile is pending; then verify playback and A/V sync on the actual iPhone/PC. Microphone audio is intentionally excluded. Bluetooth audio routing is a separate future transport. |
| Hardware decoding | D3D11VA attempted with FFmpeg software fallback | Add decoder diagnostics and a setting/guide; never disable a user's GPU globally. |
| Android screen mirroring / no USB debugging | Not implemented | Separate Android sender project and compatibility tests. The no-USB-debug claim applies to Android, not iPhone. |
| macOS receiver | Not implemented | Separate receiver port; current Windows deliverable remains Windows 11 x64. |

## Implementation stages

### Stage 0 — Preserve the working baseline
- Keep ReplayKit + VideoToolbox + Bonjour/TCP as the validated starting point.
- Keep the tested app and extension bundle identifiers.
- Keep the reference source and build logs documented.
- Do not replace this with the experimental ScreenCaptureKit/JPEG path.

### Stage 1 — Receiver usability and recording
- Visible receiver menu controls and hide/show control bar (Windows build passed).
- Visible rotation, fit/crop/stretch/original and zoom controls (Windows build passed).
- F9/menu recording to MP4 with raw H.264/HEVC fallback (Windows build passed; actual media playback still needs validation).
- Reconnect/status feedback and per-device settings persistence still to implement.

### Stage 2 — Quality and performance
- Native / 1080p / 1440p / 2K / 4K maximum-resolution presets, negotiated 30/60/120 FPS caps and 8/20/40 Mbps bitrate presets (code added; iOS resolution downscale build passed at the initial downscale commit).
- H.264/HEVC negotiation and user preference (code added), plus graceful fallback.
- Low-latency (3-frame) and smoothness (8-frame) queue modes added; adaptive bitrate and transport-aware automatic quality remain.
- Performance overlay: actual resolution, measured FPS, throughput, RTT, estimated latency, decode mode and dropped frames.
- Test target iPhone and Windows PC; report measurements rather than marketing claims.

### Stage 3 — USB and hybrid transport
- Investigate an iOS-compatible USB-C transport that does not depend on private display APIs.
- ReplayKit extension USB listener and Windows bundled iproxy bridge added; Apple Mobile Device Service prerequisite documented. Windows bridge packaging and receiver compile passed.
- USB can pre-empt Wi-Fi; Bonjour remains active for fallback. Physical attach/detach, reconnect and repeated mode switching remain untested.
- Test the exact iPhone 17 Pro Max / Windows 11 combination and cable types.

### Stage 4 — Multiple devices and virtual camera
- Up to two independent receiver processes/windows with separate decoder, audio, quality and recording state (implementation added; CI and hardware validation pending).
- Load-test the two-device limit and resource use; do not raise the cap until stable.
- Native Windows Media Foundation virtual camera exposing the mirrored phone screen feed to OBS/Zoom/Discord (the documented OBS Window Capture workaround is available in the meantime).
- Verify camera consumers and multiple simultaneous viewers.

### Stage 5 — iPhone control and audio
- Validate Bluetooth HID input on supported Windows hardware and iOS versions.
- Implement a clear setup/compatibility screen and input-method switching guidance.
- Add synchronized audio, with Bluetooth audio only where the platform and hardware path prove reliable.

### Stage 6 — Platform expansion
- Android sender (including Android-specific no-USB-debug workflow and wired gaming controls).
- macOS receiver.
- Compatibility matrix and automated regression tests per OS/device family.

## Acceptance rules
1. A GitHub green build is a compile/package pass, not a real-device mirroring pass.
2. Every feature is marked implemented, compiled, integration tested, and hardware verified separately.
3. No fake resolution upscaling, fake FPS, or unmeasured latency claims.
4. USB, wireless and hybrid are tested independently, including disconnect/reconnect.
5. Multi-device tests must verify that streams do not overwrite each other's frame queues or UI state.
6. Recording must produce a file playable by standard Windows media players.
7. Virtual webcam output must be sourced from the mirrored screen, never the phone camera.
8. Keep experimental work on this feature branch; do not merge into main until the owner approves.

## Excluded product features

Do not implement the separate DouWan Camera product's phone-camera capture, multi-lens switching, camera beauty effects, 4K/60 phone-camera output, or DouWan Media Camera device emulation. The only webcam-related feature in this parity plan is a virtual camera presenting the mirrored screen from the screen-mirroring product.