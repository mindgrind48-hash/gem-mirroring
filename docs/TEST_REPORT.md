# Gem Mirroring — Verification report

## Imported reference implementation

- Source repository: `filmybro48-ship-it/screenshare-`
- Source branch: `release-v0.1`
- Source commit: `be45c036c28280b6f318f5efcc80325e481efeeb`
- Reference GitHub Actions run: https://github.com/filmybro48-ship-it/screenshare-/actions/runs/51054309686
- Reference Windows, iOS and release jobs: PASS.
- Reference iOS toolchain: macOS 26.7.3, Xcode 26.6, iOS 26.5 SDK; runner label `macos-26-intel`.
- Reference IPA contained `ScreenShare.app` and `BroadcastExt.appex` and was unsigned.
- Owner reports that the reference implementation works on an iPhone 17 Pro Max running iOS 27.3.

## Port verification

| Check | Status | Evidence |
|---|---|---|
| ReplayKit app UI and Bonjour discovery | PASS — ported | `ios/GemMirroring/GemMirroringApp.swift` |
| ReplayKit Broadcast Upload Extension | PASS — ported and compiled | `ios/BroadcastUploadExtension/SampleHandler.swift` |
| VideoToolbox H.264/HEVC path | PASS — ported and compiled | iOS build run below |
| Shared Swift framing implementation | PASS — ported and compiled | `ios/Shared/Protocol.swift` |
| iOS device-target build | PASS | https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779 |
| IPA app + extension bundle validation | PASS | App ID `com.filmybro.screenshare`; extension ID `com.filmybro.screenshare.broadcast` |
| Unsigned IPA packaging and upload | PASS | Artifact `GemMirroring-ReplayKit-unsigned-IPA` in iOS run |
| C++ protocol build and tests | PASS | https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094210500 |
| Windows FFmpeg/D3D11 receiver build | PASS | https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094210500 |
| Windows x64 ZIP packaging | PASS | Artifact `GemMirroring-ReplayKit-Windows-x64` in Windows run |
| End-to-end hardware test of this port | NOT YET VERIFIED | Must still be installed and tried with the target iPhone and Windows PC |

### iOS toolchain and IPA inspection

- Build runner: `macos-26-intel`
- Xcode: 26.6
- SDK: iOS 26.5
- Device target: `arm64-apple-ios16.0`
- App executable: Mach-O arm64
- Broadcast extension executable: Mach-O arm64
- App bundle ID: `com.filmybro.screenshare`
- Broadcast extension bundle ID: `com.filmybro.screenshare.broadcast`
- Broadcast process mode: `RPBroadcastProcessModeSampleBuffer`
- Both app and extension are present in the unsigned IPA.

The port's compile and packaging checks passed. This does not replace installation and live streaming validation on the physical iPhone and Windows PC.
