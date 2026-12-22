# DouWan Screen Mirroring feature parity

**Reference:** DouWan's *Plug and Play Screen Mirroring for Your Phone* only.
**Excluded:** The separate *DouWan Camera — Use Your Phone as a 4K Camera for Your PC* product.

Official references:
- Product page: https://www.douwan.video/en/
- FAQ: https://www.douwan.video/faq.html
- Changelog: https://www.douwan.video/release-en.html

This is an independent implementation target. Do not copy DouWan source/binaries/branding or proprietary protocol. Competitor marketing claims are not Gem Mirroring measurements.

## Feature inventory

| Screen-mirroring feature | Current state | Gap / validation |
|---|---|---|
| iPhone/iPad screen mirroring | ReplayKit + VideoToolbox implemented; baseline app/device IPA built; owner reports reference source works on iOS 27.3 | Latest integrated iOS sender build still queued. Re-test new branch on target phone. |
| Android screen mirroring | Not implemented | Separate Android sender (MediaProjection + MediaCodec) and protocol integration. |
| Windows receiver | Implemented and compiled | Latest parity receiver CI passed. |
| macOS receiver | Not implemented | Separate platform port. |
| Wi-Fi / Bonjour discovery | Implemented in ReplayKit baseline | Reconnect and multi-PC selection improvements remain. |
| USB wired mirroring | Prototype: iOS extension NWListener on TCP 5005; Windows bundled iproxy maps localhost:5505 to phone | Windows build/package passed; real Apple Mobile Device Service, trust prompt, cable and throughput need physical test. |
| Hybrid USB + Wi-Fi fallback | USB and Bonjour routes coexist; active USB session takes priority; Wi-Fi remains discovered | Physical cable insertion/removal, reconnect and fallback sequence not tested. |
| H.264 / HEVC | VideoToolbox sender and FFmpeg receiver code; H.264/HEVC selection in UI | Verify both codecs on target device/driver. |
| 2K / 4K maximum-resolution presets | Receiver presets and iOS pixel-buffer downscale in code; no upscaling | Latest integrated iOS build pending. Verify actual source dimensions and delivered output; no native 4K claim. |
| 30 / 60 / 120 FPS request caps | Receiver controls and iOS frame pacing in code | Latest integrated iOS build pending. ReplayKit may deliver less than requested; 120 FPS not guaranteed. |
| Low latency / smoothness modes | 3-frame and 8-frame receiver queues; no B-frame reordering | End-to-end latency not measured. Under-100 ms is not guaranteed. |
| Bitrate presets | 8/20/40 Mbps requests passed to sender | Verify real bitrate, network stability and thermal behaviour on device. |
| Rotate / crop / fit / stretch / original / zoom | View menu and keyboard controls implemented | Physical usability/regression test remains. |
| Hideable control bar | H toggles receiver menu bar | Physical usability test remains. |
| Recording | F9/menu recording with FFmpeg MP4 remux and raw H.264/HEVC fallback | Build passed; verify final MP4 with real iPhone stream and crash/reconnect. |
| Simultaneous play, record and charge | Playback + recording paths; USB bridge path | USB power is cable/port-dependent; do not promise charging rate. Physical test required. |
| App audio to PC | ReplayKit app audio over TCP, Windows WASAPI playback | Advanced iOS build queued; audio quality and A/V sync not tested. No microphone forwarding. |
| DouWan Bluetooth Audio route (v4.5.0.1) | Not implemented | This is a separate Bluetooth audio connection with support checks/status/logs, not the same as ReplayKit app-audio over TCP/WASAPI. |
| iPhone PC control | Windows BLE HID-over-GATT keyboard/mouse service implemented and compiled; encrypted GATT characteristics, normal OS pairing, explicit enable/disable | Requires adapter with BLE peripheral role; physical iPhone pairing, pointer settings and key/mouse testing not done. It sends standard HID input, not arbitrary touch injection. |
| Android wired keyboard/mouse gaming control | Not implemented | Android-only path; separate Android sender and permission/input design required. |
| Multi-device | Up to two isolated receiver processes/windows; independent decode/audio/record state | CI tested two synthetic clients and a third-client rejection. Two physical iPhones not tested; no claim of 10/128 concurrent devices. |
| Mirrored-screen virtual webcam for OBS/Zoom/Discord | OBS Window Capture → OBS Virtual Camera workflow documented | Native Gem Mirroring Media Foundation virtual camera still not implemented. Output is the phone screen, not its camera. |
| Hardware decoding | D3D11VA attempted, FFmpeg software fallback | Test actual RTX 5070 behavior and diagnostics on target PC. |
| Android no-USB-debug mirroring | Not implemented | This requirement applies to Android, not iPhone. |
| macOS receiver | Not implemented | Separate platform port. |

## Implementation stages

### Stage 0 — Preserve proven baseline
- Keep ReplayKit + VideoToolbox + Bonjour/TCP as the base.
- Preserve the tested app and extension bundle IDs.
- Do not return to the experimental ScreenCaptureKit/JPEG sender.

### Stage 1 — Receiver usability and media
- Rotate, fit/crop/stretch/original, zoom, fullscreen, hideable menu: Windows build passed.
- Recording to MP4 with raw fallback: Windows build passed; test actual real-stream playback.
- Receiver status and per-device settings persistency remain.

### Stage 2 — Quality
- Native/1080p/1440p/2K/4K caps, requested 30/60/120 FPS and bitrate presets in source.
- Integrated iOS sender build pending. Report actual dimensions/FPS/bitrate; no fake upscaling or invented latency claims.
- H.264/HEVC negotiation in source; verify on target phone and PC.

### Stage 3 — USB and hybrid
- iOS extension USB listener and Windows iproxy bridge are implemented as a prototype; Windows package/build passes.
- Physical USB trust, disconnect/reconnect and Wi-Fi failover tests remain.

### Stage 4 — Multi-device and virtual webcam
- Two independent receiver windows/processes compiled; synthetic concurrent two-client test passes.
- OBS Window Capture → OBS Virtual Camera is the current mirrored-screen webcam workaround.
- Native Media Foundation virtual-camera driver remains unimplemented.

### Stage 5 — Phone control and audio
- BLE HID keyboard/mouse service now compiles in Windows CI; requires BLE peripheral mode and iPhone pairing. Physical input test pending.
- ReplayKit app audio over TCP/WASAPI is distinct from the Bluetooth Audio route in DouWan v4.5.0.1; that dedicated Bluetooth audio feature remains unimplemented.
- Microphone forwarding remains excluded.

### Stage 6 — Platform expansion
- Android sender including Android wired gaming controls/no-debug workflow.
- macOS receiver.
- Compatibility matrix and tests per device/OS.

## Current CI ledger
- Latest Windows receiver with BLE HID code, USB bridge, startup smoke test, two synthetic clients and third-client rejection: PASS — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51109874011
- Latest advanced iOS sender (USB/audio/quality) build: QUEUED — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51110697925
- Baseline ReplayKit unsigned IPA: PASS — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779
- Physical iPhone 17 Pro Max + Windows 11 verification for this feature branch: NOT YET COMPLETE.

## Verification rules
1. Green CI proves build/package only, not physical mirroring.
2. Track implementation, compilation, integration and hardware verification separately.
3. No invented resolution/FPS/latency or native-4K claims.
4. Test USB, Wi-Fi and hybrid separately, including removal/reconnect.
5. Two-device test must ensure sessions cannot overwrite frames/audio/recordings.
6. Recording files must play in standard Windows media players.
7. Virtual webcam must publish mirrored screen, never phone-camera output.
8. Keep work on this feature branch; do not merge main without owner approval.

## Excluded DouWan Camera features
Do not implement phone-camera capture, front/rear/lens switching, beauty effects, 4K/60 phone-camera output, or DouWan Media Camera emulation. The only webcam target here is the mirrored iPhone screen.
