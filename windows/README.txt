Gem Mirroring / ScreenShare Receiver — Windows 11 x64

1. Extract the entire ZIP into one folder (keep the DLLs beside the EXE).
2. Run ScreenShareReceiver.exe.
3. Allow it through Windows Firewall on a Private network. The receiver listens on TCP port 5005.
4. Open ScreenShare on the iPhone, tap Start mirroring, choose ScreenShare, then tap Start Broadcast.
5. Keep the iPhone and PC on the same Wi-Fi/LAN for wireless mode. PC Ethernet + iPhone Wi-Fi works when both are on the same router.

Menu controls: View (rotate, scale, zoom, fullscreen), Recording, Quality (30/60/120 FPS, 8/20/40 Mbps, Low-latency/Smoothness), Resolution, Codec (H.264 / HEVC preference), Audio. Quality and codec changes apply after reconnecting the iPhone broadcast. The displayed FPS remains the measured rate, not the requested cap.

Keyboard controls:
- F11 or Enter: fullscreen
- M: change scale mode (fit / stretch / crop / original)
- R: rotate 90 degrees
- Mouse wheel: zoom
- 0: reset view
- L: toggle low-latency (3-frame) / smoothness (8-frame) queue mode
- A: mute/unmute phone app audio
- T: always on top
- F9: start/stop raw H.264/HEVC recording in Videos\ScreenShare
- Escape: leave fullscreen

The window title displays dimensions, codec, decode mode, frame rate, bitrate, decode time, network estimate and dropped frames.

Current limitations:
- USB/usbmuxd mode is implemented as a prototype and still needs a physical iPhone + Windows cable test.
- App audio is implemented in code; iOS CI and hardware audio/video-sync tests are still pending. Microphone forwarding is not included.
- No pairing or encryption. Use a trusted private network.
- OBS Window Capture → OBS Virtual Camera is the current mirrored-screen webcam workaround; a native Gem Mirroring virtual camera is not included.
- One phone stream is supported at a time; multi-device mirroring is not implemented.


USB-C connection (hybrid mode):
- Install Apple's Apple Devices app or iTunes; Windows must have Apple Mobile Device Service running.
- Connect the iPhone with a data-capable USB cable and unlock it. Accept the Trust prompt if shown.
- The receiver package includes iproxy.exe and its runtime DLLs. It automatically starts the bridge from localhost TCP 5505 to the iPhone's TCP port 5005.
- In the iPhone ScreenShare broadcast extension, the USB listener and Bonjour Wi-Fi discovery run together. A valid USB session takes priority; after USB disconnect, Wi-Fi discovery can reconnect.
- If iproxy cannot start, Wi-Fi mirroring remains available. Restart the receiver after installing/updating Apple Devices.

The USB path uses libusbmuxd (LGPL-2.1-or-later); see USB-THIRD-PARTY-NOTICES.txt in the ZIP. USB support is implemented but still needs a real cable/device test on the target Windows PC.


Phone audio:
- The receiver accepts ReplayKit app audio and plays it through the default Windows output device using WASAPI.
- Use the Audio menu or press A to mute/unmute.
- This build forwards app audio, not microphone audio.
- The stream is PCM S16LE over the existing TCP transport; no cloud/audio account is used.
- Audio is still awaiting end-to-end device testing. If the Windows output device format is unsupported, audio remains unavailable while video mirroring continues.


Multi-device: the hub is being upgraded to open up to two independent phone-session windows. Each session has its own decoding/audio/recording process. This feature is pending the current Windows CI build and a two-phone hardware test.
