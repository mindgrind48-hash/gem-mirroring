Gem Mirroring / ScreenShare Receiver — Windows 11 x64

1. Extract the entire ZIP into one folder. Keep all DLLs and iproxy.exe beside ScreenShareReceiver.exe.
2. Run ScreenShareReceiver.exe.
3. Allow it through Windows Firewall on a Private network. The receiver listens on TCP port 5005.
4. For Wi-Fi, keep the iPhone and PC on the same LAN. PC Ethernet + iPhone Wi-Fi works when both are on the same router.
5. For USB, install Apple's Apple Devices app or iTunes (Apple Mobile Device Service), unlock the iPhone, connect a data-capable cable and accept the Trust prompt.

On the iPhone, open ScreenShare, tap Start mirroring, select ScreenShare, then tap Start Broadcast.

Receiver menus:
- View: rotate, fit/stretch/crop/original, zoom, reset and fullscreen.
- Recording: start/stop MP4 recording. If MP4 remux is not possible, the raw H.264/HEVC stream is retained as a fallback.
- Quality: requested 30/60/120 FPS caps and 8/20/40 Mbps bitrate presets.
- Resolution: choose maximum dimensions; native dimensions are used when no limit is selected.
- Codec: prefer H.264 or HEVC.
- Audio: mute/unmute mirrored app audio.
- Help: keyboard shortcuts and OBS setup.

Keyboard controls:
- F11 or Enter: fullscreen
- M: cycle scale mode (fit / stretch / crop / original)
- R: rotate 90 degrees
- Mouse wheel: zoom
- 0: reset view
- L: toggle low-latency (3-frame) / smoothness (8-frame) queue mode
- A: mute/unmute phone app audio
- T: always on top
- F9: start/stop recording
- H: hide/show the menu bar
- Escape: leave fullscreen

The title displays dimensions, codec, decoder mode, measured frame rate, bitrate, decode time, network estimate and dropped frames. Requested FPS/bitrate/resolution settings are not proof of delivered output quality.

USB/hybrid mode:
- The receiver package includes iproxy.exe and its runtime DLLs. It forwards localhost TCP port 5505 to the iPhone's TCP port 5005 through Apple's usbmux service.
- In the iPhone ReplayKit extension, a USB listener and Bonjour Wi-Fi discovery run together. A valid USB session takes priority; Wi-Fi remains available for fallback.
- USB requires Apple's Apple Mobile Device Service. The USB implementation is a prototype and still needs a physical cable/device test on the target Windows PC.
- If iproxy cannot start, use Wi-Fi mirroring.

Phone app audio:
- ReplayKit app audio is sent as PCM S16LE and played through the default Windows output using WASAPI.
- Microphone forwarding is not included.
- The Windows implementation compiles; the updated iOS sender has not passed its current CI build yet, and physical audio/video sync is unverified.

Multi-device:
- Up to two phone connections are handed off to separate receiver processes/windows, each with independent decode, audio and recording state.
- Windows CI passed a two-synthetic-client test and verified that a third session is rejected. Two physical iPhones have not been tested together.

Mirrored-screen webcam workflow:
- Use OBS Window Capture to capture the ScreenShare receiver window, then start OBS Virtual Camera and select that camera in Zoom/Discord/Teams.
- This is the mirrored phone screen, not the phone's front/rear camera.
- A native Gem Mirroring Media Foundation virtual-camera driver is not implemented.

Not implemented yet:
- Bluetooth HID mouse/keyboard control of iOS.
- Android sender / Android wired gaming controls.
- macOS receiver.
- Native Gem Mirroring virtual-camera driver.
- Pairing/encryption; use only a trusted private network.


iPhone mouse/keyboard control: open Help → Check Bluetooth iPhone-control support to see whether this PC's default adapter reports BLE peripheral-role support. This check does not enable remote control yet; the HID-over-GATT keyboard/mouse profile and iPhone pairing workflow remain under development. On some desktops, the Bluetooth adapter may not support peripheral role.
