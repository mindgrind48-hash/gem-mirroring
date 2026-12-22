# Gem Mirroring — Verification report

## Imported reference implementation

- Source repository: `filmybro48-ship-it/screenshare-`
- Source branch: `release-v0.1`
- Source commit: `be45c036c28280b6f318f5efcc80325e481efeeb`
- Reference GitHub Actions run: https://github.com/filmybro48-ship-it/screenshare-/actions/runs/51054309686
- Reference Windows, iOS and release jobs: PASS.
- Reference iOS toolchain: macOS 26.7.3, Xcode 26.6, iOS 26.5 SDK; workflow runner label `macos-26-intel`.
- Reference IPA contained `ScreenShare.app` and `BroadcastExt.appex` and was unsigned.
- Owner reports the reference implementation was installed and works on an iPhone 17 Pro Max running iOS 27.3.

## This port

| Check | Status |
|---|---|
| ReplayKit app UI and Bonjour discovery copied | Implemented; port CI pending |
| ReplayKit Broadcast Upload Extension copied | Implemented; port CI pending |
| VideoToolbox H.264/HEVC encoder path copied | Implemented; port CI pending |
| Shared Swift framing implementation copied | Implemented; port CI pending |
| C++ protocol library and tests copied | Implemented; port CI pending |
| Windows FFmpeg/D3D11 receiver copied | Implemented; port CI pending |
| Port iOS unsigned IPA | Not yet produced |
| Port Windows receiver ZIP | Not yet produced |
| End-to-end hardware test of this port | Pending |

The reference run is not a CI pass for this destination repository. The destination port must pass its own workflows, and a real-device/PC test is still required after packaging.
