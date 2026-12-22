# Wi-Fi Screen Mirroring MVP

## Requirements

- iPhone running iOS 27 or later.
- Windows 11 x64 PC.
- Both devices connected to the same Wi-Fi network.
- Windows Defender Firewall allows the app on the private network.

## Start mirroring

1. Extract the entire GemMirroring-Windows-x64.zip package to a folder on Windows.
2. Run Start-GemMirroring.cmd. Do not move GemMirroring.UI.exe out of the extracted folder.
3. Click Start receiver in the Windows app.
4. Copy one of the PC IPv4 addresses shown near the top of the Windows window.
5. Open Gem Mirroring on the iPhone and enter that IPv4 address.
6. Tap Start screen mirroring.
7. Approve the iOS local-network prompt if shown.
8. In Apple's ScreenCaptureKit picker, select Entire Screen and confirm sharing.

The Windows preview should show incoming frames. Tap Stop mirroring on the iPhone to end the stream.

## Network details

- Protocol: TCP
- Port: 49000
- Video packet framing: 28-byte GEMM v1 header followed by a JPEG payload
- Target output: 1280 pixels on the longest edge, up to 15 frames per second
- Transport: same-LAN Wi-Fi only

The MVP currently sends video only. It does not send app audio or microphone audio and it does not encrypt the local TCP stream. Use a trusted private network.

## What is not implemented yet

USB/usbmuxd, Bonjour discovery, TLS pairing, UDP transport, H.264/HEVC, hardware acceleration, audio mixing, recording, virtual-camera output, camera studio, and multi-device sessions are future work.
