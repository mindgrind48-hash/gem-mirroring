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

| DouWan screen-mirroring feature | Current state in ReplayKit parity branch | Implementation / acceptance target |
|---|---|---|
| Plug-and-play wireless discovery | Implemented in baseline ReplayKit sender | Bonjour discovery on the same LAN; connection errors and reconnect status must be visible. |
| USB wired mirroring | Prototype code present: ReplayKit extension NWListener on device TCP 5005; Windows auto-starts bundled iproxy to localhost 5505; depends on Apple Mobile Device Service | Windows packaging/startup CI passed. Current advanced iOS changes still await CI. Physical validation is required on target iPhone/Windows PC/cable. |
| Automatic wired/wireless hybrid mode | USB and Bonjour Wi-Fi paths run together; an arriving USB connection pre-empts Wi-Fi; Wi-Fi discovery remains live for fallback | Physical USB insertion/removal, repeated switching and reconnect still untested. |
| H.264 mirroring | Implemented and compiled in baseline | Preserve VideoToolbox H.264 path and cross-language framing tests. |
| H.265/HEVC mirroring | Implemented in sender/receiver; Windows Codec menu can prefer HEVC | Negotiate capability and test on target iPhone and Windows decoder. |
| Resolution controls (native / 1080p / 1440p / 2K / 4K where genuinely possible) | Windows Resolution menu sends maximum dimensions; iOS VideoToolbox pixel-transfer downscales with aspect ratio preserved and no upscaling. Initial iOS downscale build passed at run 51099072169. | Later integrated sender changes are awaiting iOS CI. Verify actual dimensions/quality on target device; 4K is a cap and the phone source may be smaller. |
| Frame-rate controls (30 / 60 / 120 where supported) | Windows Quality menu negotiates 30/60/120 FPS caps with the iPhone encoder | The latest integrated iOS sender changes are awaiting CI. 120 is a requested cap only and depends on what ReplayKit actually supplies. |
| Low-latency mode | Receiver menu / `L` selects a 3-frame queue; smoothness selects 8 frames. Sender avoids B-frame reordering and bounds outstanding frames; 8/20/40 Mbps presets are exposed. | Adaptive bitrate and measured end-to-end latency remain; physical latency benchmarks are pending. |
| Simultaneous play, record and charge | Recording menu/F9 and MP4 remux path added; raw fallback retained. USB charging is a physical property of the cable/port, not guaranteed by software. | Windows code compiled. Verify MP4 playback on real streams and charging while the USB transport is active. |
| Video rotation | Implemented via keyboard shortcut and visible View menu | Persist per-device preference. |
| Crop / fit / stretch / original / zoom | Implemented via keyboard shortcuts and visible View menu | Persist per-device preferences. |
| Hidden control bar | Implemented; hide/show receiver menu bar via H and View menu | Validate usability in a real receiver session. |
| Control iPhone from PC | Windows BLE peripheral-role capability check is implemented and compiled; actual HID-over-GATT keyboard/mouse control is not implemented | Help menu reports whether the PC adapter supports BLE peripheral role. Next: implement HID-over-GATT reports, pairing flow and validate iOS pointer/keyboard control on hardware. |
| Keyboard/mouse mobile gaming | DouWan lists this for Android wired only | Not part of the current iPhone build. Android sender/control support requires a separate Android port. |
| Multi-device mirroring | Implemented in code as up to two isolated receiver child processes/windows. Windows CI passed two concurrent synthetic clients and confirmed a third is rejected (run 51106711598). | Each phone has its own decoder, window, audio queue and recording file. Two physical iPhones and resource use still need testing. The reference plan comparison says 2 Free / 10 VIP while marketing says up to 128; start with a verified 2-device target, not an untested 128 claim. |
| Mirrored-screen virtual webcam for OBS / Zoom / Discord | OBS Window Capture → OBS Virtual Camera workflow and in-app Help instructions added; native Gem Windows Media Foundation virtual-camera driver not implemented | OBS workflow publishes the mirrored receiver window (not the phone camera). A native Media Foundation virtual-camera driver remains later work. |
| Audio to PC | ReplayKit app-audio PCM frames (S16 and Float32 source conversion) and Windows WASAPI playback added. Windows build passed; A mute control/menu exists. | Current integrated iOS audio sender is awaiting the queued iOS CI build. Verify playback and A/V sync on the actual iPhone/PC. Microphone audio is intentionally excluded. |
| Bluetooth Audio route (DouWan v4.5.0.1 addition) | Not implemented | Add optional Bluetooth audio transport/route detection, connection status and logs as a separate path for missing in-game voice chat. ReplayKit app audio over TCP is not a substitute for this route. |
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
- Visible receiver menu controls and hide/show menu bar: Windows build passed.
- Rotation, fit/crop/stretch/original and zoom controls: Windows build passed.
- F9/menu recording to MP4 with raw H.264/HEVC fallback: Windows build passed; actual media playback still needs validation.
- Reconnect/status feedback and per-device settings persistence remain.

### Stage 2 — Quality and performance
- Native / 1080p / 1440p / 2K / 4K maximum-resolution presets, negotiated 30/60/120 FPS caps and 8/20/40 Mbps bitrate presets are in code. Initial resolution-scaling iOS build passed at run 51099072169; later integration changes are awaiting iOS CI.
- H.264/HEVC negotiation and user preference are in code; verify both codecs on the target iPhone and PC.
- Low-latency (3-frame) and smoothness (8-frame) queue modes are implemented; adaptive bitrate and transport-aware automatic quality remain.
- Performance overlay reports actual resolution, measured FPS, throughput, RTT, estimated network latency, decode mode and dropped frames.
- Test target iPhone and Windows PC; report measurements rather than marketing claims.

### Stage 3 — USB and hybrid transport
- ReplayKit extension USB listener and Windows bundled iproxy bridge are implemented as a prototype; Apple Mobile Device Service prerequisite is documented.
- Windows bridge packaging and receiver compile/startup CI passed.
- USB can pre-empt Wi-Fi; Bonjour remains available for fallback in code.
- Current integrated iOS sender changes are awaiting CI; physical attach/detach, reconnect and repeated mode switching remain untested.
- Test the exact iPhone 17 Pro Max / Windows 11 combination and cable types.

### Stage 4 — Multiple devices and virtual camera
- Up to two independent receiver processes/windows with separate decoder, audio, quality and recording state are implemented.
- Windows CI passed two synthetic concurrent clients and the third-session rejection at run 51106711598.
- Two physical iPhones and resource use still need testing; do not raise the cap until stable.
- OBS Window Capture → OBS Virtual Camera publishes the mirrored screen today.
- A native Windows Media Foundation virtual camera exposing the mirrored phone screen feed remains unimplemented.

### Stage 5 — iPhone control and audio
- ReplayKit app audio and Windows WASAPI playback are implemented in source; Windows compile passed. The iOS Float32/S16 conversion is awaiting its latest CI build; physical audio/A/V-sync tests remain.
- Windows capability detection uses `BluetoothAdapter.IsPeripheralRoleSupported` and the receiver Help menu reports compatibility. Implement the HID-over-GATT keyboard/mouse service, pairing flow, iOS pointer/keyboard setup guide, and physical test. Do not claim full remote touch control where iOS does not expose a public API.
- DouWan's newer Bluetooth Audio route for missing in-game voice chat is separate from ReplayKit app audio and remains to be implemented.

### Stage 6 — Platform expansion
- Android sender (including Android-specific no-USB-debug workflow and wired gaming controls).
- macOS receiver.
- Compatibility matrix and automated regression tests per OS/device family.

## Current CI ledger

- Windows parity build, USB helper package, Bluetooth peripheral capability check, two-session synthetic integration test and startup smoke test: PASS — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51108046027
- Latest advanced iOS sender build including Float32/S16 app-audio conversion: QUEUED, runner not assigned — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51108483886
- Previous baseline ReplayKit IPA build: PASS — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779
- Initial resolution-scaling sender build: PASS — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51099072169
- Physical iPhone 17 Pro Max + Windows 11 end-to-end tests: NOT YET VERIFIED for this feature branch.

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
