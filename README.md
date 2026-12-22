# Gem Mirroring — ReplayKit screen mirroring

This branch uses the ReplayKit-based implementation imported from the owner's working `filmybro48-ship-it/screenshare-` repository (`release-v0.1`, source commit `be45c036c28280b6f318f5efcc80325e481efeeb`). The owner reports that the reference implementation works on their iPhone 17 Pro Max running iOS 27.3.

## Active mirroring path

1. The iPhone/iPad app starts a ReplayKit Broadcast Upload Extension.
2. ReplayKit delivers screen frames; VideoToolbox encodes H.264 or HEVC.
3. The phone can connect to the PC over Bonjour-discovered Wi-Fi, or through the experimental USB/usbmuxd tunnel.
4. The Windows receiver decodes with FFmpeg (D3D11VA hardware decode where available, software fallback) and renders with Direct3D 11.
5. The receiver supports MP4 remux recording, quality controls, app-audio playback, BLE HID keyboard/mouse input, and up to two independent receiver windows.

Original app identifiers are preserved:
- App: `com.filmybro.screenshare`
- Broadcast extension: `com.filmybro.screenshare.broadcast`

## Current build status

- **Windows receiver:** latest parity build passed on [run 51109874011](https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51109874011), commit `d21ec86bb20eda13a06a1168029b708920b1209b`. It compiled the BLE HID GATT service, packaged FFmpeg and iproxy dependencies, passed receiver startup smoke test and passed two synthetic phone sessions plus third-session rejection.
- **Latest Windows package:** artifact `GemMirroring-ReplayKit-Windows-x64`, ID `17568218115`. This ZIP includes the receiver executable, FFmpeg runtime DLLs, iproxy and USB bridge runtime DLLs.
- **iOS baseline:** a device-target unsigned IPA was built successfully at [run 51094074779](https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51094074779). It contains the baseline ReplayKit app and extension, not the newest USB/audio/quality code.
- **Advanced iOS sender:** current source includes USB listener/Wi-Fi fallback, ReplayKit app-audio forwarding and negotiated resolution/FPS/bitrate. Latest iOS device build [run 51110697925](https://github.com/mindgrind48-hash/gem-mirroring/actions/runs/51110697925) is queued on the Intel macOS 26 runner and has not compiled yet. There is no new IPA for these advanced changes.

## Windows setup

1. Extract the entire Windows ZIP into one folder; keep all DLLs and `iproxy.exe` beside `ScreenShareReceiver.exe`.
2. Run `ScreenShareReceiver.exe`.
3. Allow it through Windows Firewall on a Private network.
4. For Wi-Fi, keep the iPhone and PC on the same LAN.
5. For USB, install Apple's Apple Devices app or iTunes so Apple Mobile Device Service is present, connect a data-capable cable, unlock the iPhone and accept the Trust prompt.
6. Open ScreenShare on the iPhone, tap **Start mirroring**, select ScreenShare, then tap **Start Broadcast**.

## Receiver features in this branch

- View menu: rotate, fit/stretch/crop/original, zoom and fullscreen.
- Hide/show the receiver menu bar with **H**.
- Record with **F9** or the Recording menu. The receiver remuxes the captured stream to MP4 when FFmpeg can parse it; it keeps the raw H.264/HEVC stream as a fallback if remuxing fails.
- Quality controls: requested 30/60/120 FPS caps and 8/20/40 Mbps bitrate presets. These are requests, not proof of delivered FPS or bitrate.
- Resolution and H.264/HEVC preference controls; output never upscales and labels itself as native 4K.
- Low-latency (3-frame) and smoothness (8-frame) receiver queues.
- ReplayKit app-audio forwarding to Windows WASAPI is implemented in code; its advanced iOS build and physical audio/sync tests remain pending. Microphone forwarding is not included.
- Up to two concurrent phone sessions use separate receiver child processes/windows. CI tested two synthetic phone connections and third-session rejection; two physical iPhones have not been tested together.
- **Bluetooth HID keyboard/mouse:** enable with Help → Start / Stop iPhone keyboard and mouse control, then pair the PC from iPhone Settings → Bluetooth. It requires a Bluetooth adapter that supports Windows BLE peripheral role. It sends standard keyboard/mouse input; it does not inject arbitrary touchscreen gestures. The Windows implementation compiles, but physical pairing/input on the target iPhone has not yet been verified.
- Mirrored-screen OBS workflow: OBS Window Capture + OBS Virtual Camera. This publishes the phone **screen**, not its camera.

## Important limitations and remaining parity work

- USB/usbmuxd is a prototype. CI verifies packaging and receiver startup, not a real iPhone cable session. USB attach/detach and Wi-Fi fallback need physical verification.
- Advanced iOS source changes for USB, audio and quality negotiation are awaiting the queued iOS build. The baseline IPA does not contain those advanced changes.
- **Bluetooth Audio route** (separate Bluetooth phone-audio transport added by DouWan v4.5.0.1) is not implemented. Gem Mirroring currently sends ReplayKit app audio over its TCP session and plays it through the Windows default output; that does not replicate DouWan's separate Bluetooth Audio route.
- A native Gem Mirroring Media Foundation virtual-camera driver is not implemented; OBS Window Capture → OBS Virtual Camera is the current workaround.
- Android sender and macOS receiver are separate platform ports and are not implemented in this iPhone-to-Windows target.
- No pairing/encryption is implemented for the Wi-Fi/USB video transport. Use only a trusted private network. BLE HID uses encrypted GATT characteristics and operating-system Bluetooth pairing.
- Protected/DRM content may be unavailable to ReplayKit.
- 2K/4K, 120 FPS and under-100 ms latency are not guaranteed. The app must report measured source resolution, delivered FPS and measured latency; do not upscale and label it native 4K.

## Scope

The target is iPhone/iPad to Windows 11. This branch targets DouWan's **Plug and Play Screen Mirroring** product only. It excludes DouWan Camera phone-camera capture, multi-lens switching, beauty effects and camera-device streaming. See [DOUWAN_SCREEN_MIRRORING_PARITY.md](docs/DOUWAN_SCREEN_MIRRORING_PARITY.md) for the feature inventory and acceptance criteria.

`main` remains unchanged; do not merge the feature branch until the advanced iOS build and physical-device checks are complete.
