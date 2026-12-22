# Wi-Fi Screen Mirroring MVP

## Requirements

- iPhone running iOS 27 or later.
- Windows 11 x64 PC.
- Both devices connected to the same local Wi-Fi network.
- Windows Defender Firewall must allow the receiver on the Private network profile.

## Start the Windows receiver

1. Extract the complete GemMirroring-Windows-x64.zip to a folder.
2. Run Start-GemMirroring.cmd.
3. Click Start receiver.
4. Copy one of the PC IPv4 addresses shown at the top of the window.

Keep the full extracted folder together. Do not move GemMirroring.UI.exe by itself.

## Start the iPhone sender

1. Install a properly signed build of Gem Mirroring on the iPhone.
2. Open the app and enter the PC IPv4 address.
3. Tap Connect and share screen.
4. Approve the system sharing picker and select Entire Screen.
5. The Windows preview should begin displaying frames.

The first connection causes iOS to request local-network access. If Windows Firewall prompts, allow the app on Private networks only.

## MVP protocol

The current preview uses one simple TCP stream:

- 4-byte unsigned big-endian payload length.
- Exactly that many JPEG bytes.
- Repeat until the connection closes.

The receiver reads the prefix and payload exactly because TCP does not preserve individual send boundaries. Empty, malformed, truncated, and oversized frames are rejected. The maximum JPEG payload is 4 MiB.

This private MVP framing is separate from the future GEMM v1 media protocol. GEMM v1 specifies H.264/HEVC video access units, not JPEG images.

## Current limits

- iOS 27+ only. ScreenCaptureKit full-display capture is required.
- JPEG video only, up to 1280 pixels on the longest edge and 15 FPS.
- One iPhone connection at a time.
- No audio, USB, discovery, TLS pairing, hardware H.264/HEVC, recording, or virtual camera.
- Local TCP is not encrypted; use a trusted private Wi-Fi network.
- No physical-device end-to-end test has yet been recorded.
