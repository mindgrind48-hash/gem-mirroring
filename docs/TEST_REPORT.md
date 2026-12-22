# Gem Mirroring — Verification report

## Imported working reference

- Source repository: `filmybro48-ship-it/screenshare-`
- Source branch: `release-v0.1`
- Source commit: `be45c036c28280b6f318f5efcc80325e481efeeb`
- Reference GitHub Actions run: https://github.com/filmybro48-ship-it/screenshare-/actions/runs/51054309686
- Reference Windows, iOS and release jobs: PASS.
- Reference iOS toolchain: macOS 26.7.3, Xcode 26.6, iOS 26.5 SDK; runner label `macos-26-intel`.
- Reference IPA contained `ScreenShare.app` and `BroadcastExt.appex` and was unsigned.
- Owner reports that the reference implementation works on an iPhone 17 Pro Max running iOS 27.3.

## ReplayKit port baseline

| Check | Status | Evidence |
|---|---|---|
| ReplayKit app UI and Bonjour discovery | PASS — ported | `ios/GemMirroring/GemMirroringApp.swift` |
| ReplayKit Broadcast Upload Extension | PASS — ported and compiled | `ios/BroadcastUploadExtension/SampleHandler.swift` |
| VideoToolbox H.264/HEVC baseline path | PASS — compiled | baseline iOS build run below |
| Shared Swift framing implementation | PASS — compiled | `ios/Shared/Protocol.swift` |
| iOS device-target baseline build and unsigned IPA | PASS | https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779 |

## Latest parity-branch Windows verification

- Branch: `feature/screen-mirroring-parity`
- Latest Windows run: PASS — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51109874011
- Windows source commit: `d21ec86bb20eda13a06a1168029b708920b1209b`
- Verified steps: FFmpeg download, libusbmuxd/iproxy installation, protocol checks (27 checks / 0 failures), Windows H.264/HEVC receiver compilation, full runtime ZIP packaging, 5-second startup smoke test, and two concurrent synthetic phone clients with third-session rejection.
- The receiver includes the BLE HID GATT keyboard/mouse service; the HID implementation compiled in this run. It requires a PC adapter supporting BLE peripheral role and encrypted operating-system Bluetooth pairing.
- Windows package artifact: `GemMirroring-ReplayKit-Windows-x64`, artifact ID `17568218115` (downloaded as `GemMirroring-Windows-Parity-Bluetooth-HID.zip`).
- The two-session check is a synthetic TCP integration test, not a test with two physical phones.
- USB helper packaging and process startup are CI-verified; an actual iPhone cable session is not.

## Advanced iOS sender build status

- Current integrated iOS sender source includes the USB listener / Wi-Fi fallback, ReplayKit app-audio PCM forwarding and negotiated resolution/FPS/bitrate settings.
- Current workflow runner: `macos-26-intel` (same runner family that successfully built the reference app).
- Latest iOS build run: QUEUED; no runner/compile steps yet — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51110697925
- Therefore the baseline IPA is not proof that the newer USB/audio/quality integrated iOS source compiles. A new IPA must be produced from the latest feature branch after this queued run passes.
- Earlier initial resolution scaling compiled at https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51099072169.
- Baseline unsigned IPA build passed at https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779.

## Physical-device verification still required

| Feature | Current verification |
|---|---|
| Wi-Fi mirroring on owner's iPhone 17 Pro Max / iOS 27.3 | Owner reports source reference works; new parity build must be re-tested |
| USB cable mirroring and Apple Mobile Device Service trust | Not yet physically tested |
| USB ↔ Wi-Fi fallback / reconnect | Not yet physically tested |
| App-audio playback and A/V sync | Not yet physically tested |
| MP4 recording playback from real frames | Not yet physically tested |
| Two physical iPhones at once | Not yet physically tested |
| BLE HID pairing and mouse/keyboard control | Windows service compiled; physical iPhone pairing/input not yet tested |
| Measured native resolution / delivered FPS / latency | Not yet benchmarked on target hardware |
| OBS Virtual Camera from receiver Window Capture | Documented workaround; local OBS test still required |
| Native Gem Mirroring Media Foundation virtual camera | Not implemented |
| DouWan dedicated Bluetooth Audio route | Not implemented; ReplayKit app audio over TCP/WASAPI is a separate route |

The latest Windows CI pass does not replace the pending advanced iOS build or physical-device tests. Keep these distinctions visible in releases and documentation.
