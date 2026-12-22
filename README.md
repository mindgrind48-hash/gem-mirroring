# Gem Mirroring — ReplayKit screen mirroring

This branch uses the ReplayKit-based implementation imported from the owner's working `filmybro48-ship-it/screenshare-` repository (`release-v0.1`, source commit `be45c036c28280b6f318f5efcc80325e481efeeb`). The owner reports that the reference implementation works on their iPhone 17 Pro Max running iOS 27.3.

## Active mirroring path

1. The iPhone/iPad app starts a ReplayKit Broadcast Upload Extension.
2. ReplayKit delivers screen frames; VideoToolbox encodes H.264 or HEVC.
3. The phone can connect to the PC over Bonjour-discovered Wi-Fi, or through the experimental USB/usbmuxd tunnel.
4. The Windows receiver decodes with FFmpeg (D3D11VA hardware decode where available, software fallback) and renders with Direct3D 11.
5. The receiver supports recording, quality controls, audio playback, and up to two independent receiver windows.

Original app identifiers are preserved:
- App: `com.filmybro.screenshare`
- Broadcast extension: `com.filmybro.screenshare.broadcast`

## Current build status

- **Windows receiver:** latest parity branch CI passed on commit `38cb0a274deea0e4af17401b2a375b1e86c4da81`. The run built the receiver, packaged FFmpeg and iproxy dependencies, passed the startup smoke test, and passed the automated two-session/rejection test.
  - [Windows CI run](https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51106711598)
  - Package artifact: `GemMirroring-ReplayKit-Windows-x64`
- **iOS baseline:** a device-target unsigned IPA was previously built successfully on the Intel macOS runner at [run 51094074779](https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779). That artifact contains the baseline ReplayKit app and extension.
- **Advanced iOS sender changes:** USB listener, app-audio forwarding, and negotiated resolution/FPS/bitrate changes are in source, but their current iOS build run [51102004697](https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51102004697) is still queued. Do not treat those additions as compiled or ready until that run passes and a new IPA is uploaded.

## Windows setup

1. Extract the whole Windows ZIP into one folder; keep all DLLs and `iproxy.exe` beside `ScreenShareReceiver.exe`.
2. Run `ScreenShareReceiver.exe`.
3. Allow it through Windows Firewall on a Private network.
4. For Wi-Fi, keep the iPhone and PC on the same LAN.
5. For USB, install Apple's Apple Devices app or iTunes so Apple Mobile Device Service is present, connect a data-capable cable, unlock the iPhone and accept the Trust prompt.
6. Open ScreenShare on the iPhone, tap **Start mirroring**, select ScreenShare, then tap **Start Broadcast**.

## Receiver features in this branch

- View menu: rotate, fit/stretch/crop/original, zoom and fullscreen.
- Hide/show the receiver menu bar with **H**.
- Record with **F9** or the Recording menu. The receiver remuxes the captured stream to MP4 when FFmpeg can parse it; it keeps the raw H.264/HEVC stream as a fallback if remuxing fails.
- Quality controls: requested 30/60/120 FPS caps and 8/20/40 Mbps bitrate presets. Requested caps are not guaranteed; actual FPS must be measured on the device.
- Resolution and H.264/HEVC preference controls.
- Low-latency (3-frame) and smoothness (8-frame) receiver queues.
- ReplayKit app-audio forwarding to Windows WASAPI is implemented in code; its iOS build and hardware audio/sync tests remain pending.
- Up to two concurrent phone sessions use separate receiver child processes/windows. CI tested two synthetic phone connections and a third-session rejection; two physical iPhones have not yet been tested together.
- Mirrored-screen OBS workflow: OBS Window Capture + OBS Virtual Camera. This publishes the phone **screen**, not its camera.

## Important limitations and remaining parity work

- USB/usbmuxd is a prototype. CI verifies packaging and process startup, not a real iPhone cable session. USB attach/detach and Wi-Fi fallback need physical verification.
- The advanced iOS source changes for USB, audio and quality negotiation are awaiting the queued iOS build. The baseline IPA does not contain those advanced changes.
- Bluetooth mouse/keyboard control of the iPhone is not implemented.
- A native Gem Mirroring Media Foundation virtual-camera driver is not implemented; the OBS Window Capture workflow is the current workaround.
- Android sender and macOS receiver are separate platform ports and are not implemented in this iPhone-to-Windows target.
- No pairing or encryption is implemented. Use only a trusted private network.
- Protected/DRM content may be unavailable to ReplayKit.
- 2K/4K, 120 FPS, and under-100 ms latency are not guaranteed. The app must report measured source resolution, delivered FPS and measured latency; do not upscale and label it native 4K.
- App-audio forwarding does not include microphone capture.

## Scope

The target is iPhone/iPad to Windows 11. This branch targets DouWan's **Plug and Play Screen Mirroring** feature set only. It excludes DouWan Camera phone-camera capture, multi-lens switching, beauty effects and camera-device streaming. See [DOUWAN_SCREEN_MIRRORING_PARITY.md](docs/DOUWAN_SCREEN_MIRRORING_PARITY.md) for the feature inventory and acceptance criteria.

`main` remains unchanged; do not merge the feature branch until the outstanding iOS build and physical-device checks are complete.


## iPhone control compatibility

The receiver now checks whether the PC's default Bluetooth adapter supports the Windows BLE peripheral role and exposes the result under **Help → Check Bluetooth iPhone-control support**. This is only a compatibility check: the HID-over-GATT keyboard/mouse service and iPhone pairing/control flow are not implemented yet. DouWan's FAQ explicitly says iPhone control requires Windows Bluetooth peripheral mode and that desktop adapters may not support it.
