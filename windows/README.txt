Gem Mirroring / ScreenShare Receiver — Windows 11 x64

1. Extract the entire ZIP into one folder (keep the DLLs beside the EXE).
2. Run ScreenShareReceiver.exe.
3. Allow it through Windows Firewall on a Private network. The receiver listens on TCP port 5005.
4. Open ScreenShare on the iPhone, tap Start mirroring, choose ScreenShare, then tap Start Broadcast.
5. Keep the iPhone and PC on the same Wi-Fi/LAN. PC Ethernet + iPhone Wi-Fi works when both are on the same router.

Menu controls: View (rotate, scale, zoom, fullscreen), Recording, Quality (30/60/120 FPS and 8/20/40 Mbps), Codec (H.264 / HEVC preference). Quality and codec changes apply after reconnecting the iPhone broadcast. The displayed FPS remains the measured rate, not the requested cap.

Keyboard controls:
- F11 or Enter: fullscreen
- M: change scale mode (fit / stretch / crop / original)
- R: rotate 90 degrees
- Mouse wheel: zoom
- 0: reset view
- T: always on top
- F9: start/stop raw H.264/HEVC recording in Videos\ScreenShare
- Escape: leave fullscreen

The window title displays dimensions, codec, decode mode, frame rate, bitrate, decode time, network estimate and dropped frames.

Limits in this baseline:
- Wi-Fi/LAN only; no USB-C transport.
- Video only; no audio forwarding.
- No pairing or encryption. Use a trusted private network.
- No OBS virtual camera integration.
