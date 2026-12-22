# Gem Mirroring — ReplayKit baseline

This branch replaces the previous experimental ScreenCaptureKit/JPEG path with the ReplayKit-based implementation from the owner's working `filmybro48-ship-it/screenshare-` repository (`release-v0.1`, source commit `be45c036c28280b6f318f5efcc80325e481efeeb`). The owner reports that this reference implementation works on their iPhone 17 Pro Max running iOS 27.3.

## Active mirroring path

1. The iPhone app discovers the Windows receiver using Bonjour (`_screenshare._tcp`).
2. The user starts the system ReplayKit broadcast from the app.
3. The Broadcast Upload Extension receives screen sample buffers and encodes H.264/HEVC with VideoToolbox.
4. The extension sends framed video over TCP port `5005` on the local network.
5. The Windows receiver decodes with FFmpeg (D3D11VA hardware decode where available, software fallback) and renders with Direct3D 11.

The original app identifiers are preserved so an existing ScreenShare installation keeps its identity:
- App: `com.filmybro.screenshare`
- Broadcast extension: `com.filmybro.screenshare.broadcast`

## Build outputs

- iOS: unsigned device IPA, built using the same `macos-26-intel` runner used successfully by the reference repository. The iOS deployment target is 16.0. The reference run used Xcode 26.6 / iOS 26.5 SDK.
- Windows: complete x64 ZIP containing `ScreenShareReceiver.exe` and the required FFmpeg runtime DLLs.

The iOS workflow checks that both app and extension binaries are present, validates their bundle identifiers and verifies `RPBroadcastProcessModeSampleBuffer` before packaging.

## Use

1. Extract the Windows ZIP as a complete folder and run `ScreenShareReceiver.exe`.
2. Allow the receiver through Windows Firewall on a private network.
3. Keep the iPhone and PC on the same local network. Ethernet on the PC and Wi-Fi on the iPhone are fine when they share the same LAN.
4. Open ScreenShare on the iPhone, tap **Start mirroring**, select the ScreenShare broadcast, and tap **Start Broadcast**.

## Current scope and limitations

- Wi-Fi/LAN mirroring is implemented. A USB/usbmuxd bridge prototype is in the Windows package; it still needs physical-device verification.
- ReplayKit app-audio to WASAPI playback is implemented in code and has passed the Windows compile; the iOS audio change still awaits its own CI build and physical testing. Microphone forwarding is not included.
- The TCP stream is not encrypted or paired. Use only on a trusted private network.
- OBS Window Capture → OBS Virtual Camera is documented as a workaround for publishing the mirrored screen. A native Gem Mirroring Media Foundation virtual-camera driver is not implemented yet.
- The iPhone must explicitly start each ReplayKit broadcast. Protected/DRM content may be unavailable to ReplayKit.
- Bonjour currently connects the extension to the first discovered receiver; the Windows receiver still handles one active phone stream at a time.

## Verification policy

The source repository's latest `release-v0.1` run (`51054309686`) passed its Windows, iOS and release jobs. Its iOS log shows macOS 26.7.3, Xcode 26.6, and the iOS 26.5 SDK; the generated IPA included the `BroadcastExt.appex`. The owner reports a successful real-device test on iOS 27.3. This port must pass its own CI before its artifacts are called ready; the CI build alone is not a substitute for an end-to-end test.


## Screen-mirroring feature parity

See [DOUWAN_SCREEN_MIRRORING_PARITY.md](docs/DOUWAN_SCREEN_MIRRORING_PARITY.md) for the feature-by-feature comparison, staged implementation and verification criteria. This work targets DouWan's phone **screen mirroring** product only; it excludes the separate DouWan Camera phone-camera product.


### Receiver controls

The Windows receiver now has a View menu for scale mode, rotation, zoom, reset and fullscreen, plus a Recording menu. Press **H** to hide/show the menu bar, **F9** to start/stop recording, **M** to cycle fit/stretch/crop/original, **R** to rotate and use the mouse wheel to zoom. Recordings are remuxed to MP4 when FFmpeg can parse the stream; the raw H.264/HEVC stream is kept as a fallback if remuxing fails.

The receiver's **Quality** menu negotiates 30/60/120 FPS caps and 8/20/40 Mbps bitrate on the next connection. The **Codec** menu can prefer H.264 or H.265/HEVC. The window title shows requested caps alongside measured FPS/throughput; 120 FPS is not guaranteed by iOS.


## Mirrored screen in OBS / Zoom / Discord

The Windows receiver Help menu includes this setup, and the full steps are in [OBS_VIRTUAL_CAMERA.md](docs/OBS_VIRTUAL_CAMERA.md). This uses OBS Window Capture + OBS Virtual Camera to publish the mirrored phone **screen**; it does not add phone-camera capture.


## USB-C and Wi-Fi hybrid connection

The ReplayKit broadcast extension now listens for a local TCP connection on device port 5005 while keeping Bonjour Wi-Fi discovery active. The Windows package starts the bundled `iproxy.exe` helper on localhost port 5505 and forwards it to the iPhone's port 5005. When a valid USB stream arrives, it takes priority over an existing Wi-Fi stream; if the USB connection drops, the iPhone's Bonjour browser remains available for Wi-Fi reconnection.

**Windows prerequisite:** install Apple's **Apple Devices** app or iTunes so Apple Mobile Device Service is present. The bundled `iproxy` comes from the official libusbmuxd project and is distributed with its runtime DLLs and third-party notice. Use a data-capable USB cable and unlock/trust the PC on the iPhone. This USB route has not yet been physically tested with the target phone and PC.


## Phone app audio to Windows

The ReplayKit extension now forwards the phone's **app audio** as bounded PCM S16LE packets. The Windows receiver plays the stream through the default Windows audio output with WASAPI and resamples through FFmpeg's libswresample. Use the receiver's Audio menu (or **A**) to mute/unmute it. Microphone forwarding is intentionally not enabled in this build. This path is awaiting CI and hardware validation.

The **Quality** menu also provides **Low-latency mode** (3-frame receiver queue) and **Smoothness mode** (8-frame queue). Press **L** to toggle. These are queue policies, not measured latency guarantees.


## Multiple phones

The receiver branch now has a two-session design: the PC hub hands each phone connection to its own receiver process/window, so the decoder, audio and recording state are separate. This code is undergoing Windows CI and has not yet been validated with two physical iPhones at once.
