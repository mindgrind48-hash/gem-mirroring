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
| iOS device-target build and unsigned IPA packaging | PASS | https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779 |
| IPA app + extension bundle validation | PASS | App ID `com.filmybro.screenshare`; extension ID `com.filmybro.screenshare.broadcast` |
| C++ protocol library and tests | PASS | https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094210500 |
| Windows FFmpeg/D3D11 receiver build and ZIP packaging | PASS | https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094210500 |

## Feature parity branch — latest verified Windows build

- Branch: `feature/screen-mirroring-parity`
- Commit: `38cb0a274deea0e4af17401b2a375b1e86c4da81`
- Windows CI: PASS — https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51106711598
- Verified steps: FFmpeg download, libusbmuxd/iproxy installation and packaging, 27 protocol checks (0 failures), Windows H.264/HEVC receiver compilation, full runtime ZIP packaging, 5-second startup smoke test, and two concurrent synthetic phone clients with a third-session rejection.
- Windows package artifact: `GemMirroring-ReplayKit-Windows-x64` (artifact ID `17568621023`).
- The two-session check is a synthetic TCP integration test, not a test with two physical phones.
- USB packaging and iproxy startup are CI-verified; a real USB cable/iPhone session is not.

## Advanced iOS sender build status

- The latest integrated iOS sender source includes the USB listener / Wi-Fi fallback, ReplayKit app-audio PCM forwarding, and negotiated resolution/FPS/bitrate settings.
- The current build run is still queued and has not executed compiler steps: https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51102004697
- Earlier initial resolution-scaling code compiled successfully at: https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51099072169
- The previous baseline ReplayKit IPA build passed at: https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779
- Therefore, the baseline IPA is not proof that the newer USB/audio integrated iOS source compiles. A new IPA must be produced from the latest feature branch after the queued iOS run passes.

## Physical-device verification still required

| Feature | Current verification |
|---|---|
| Wi-Fi mirroring on owner's iPhone 17 Pro Max / iOS 27.3 | Owner reports source reference works; new parity build must be re-tested |
| USB cable mirroring and trust / Apple Mobile Device Service | Not yet physically tested |
| USB ↔ Wi-Fi fallback / reconnect | Not yet physically tested |
| App audio playback and A/V sync | Not yet physically tested |
| MP4 recording playback from real frames | Not yet physically tested |
| Two physical iPhones at once | Not yet physically tested |
| Measured native resolution / delivered FPS / latency | Not yet benchmarked on the target hardware |
| OBS Virtual Camera from receiver Window Capture | Documented workaround; local OBS test still required |
| Bluetooth HID control of iPhone | Not implemented |

The latest Windows CI pass does not replace the pending advanced iOS build or real-device tests. Keep these distinctions visible in releases and documentation.
