# Known Limitations

## Implemented in the current Wi-Fi MVP

- iOS 27+ system display selection through ScreenCaptureKit.
- Local TCP transport from iPhone to Windows on port 49000.
- JPEG frame transport using the shared GEMM v1 packet header.
- Windows WinUI preview receiver.

The current MVP targets up to 1280 pixels on the longest edge at 15 FPS. Video only is sent.

## Not implemented yet

1. USB-C/usbmuxd transport and automatic USB/Wi-Fi failover.
2. Bonjour discovery and authenticated TLS pairing.
3. H.264/HEVC VideoToolbox encoding and hardware decoding on Windows.
4. App audio and microphone capture/transport/mixing.
5. NVIDIA NVENC recording, WASAPI mixing, and hardware-specific performance tuning.
6. Windows Media Foundation virtual camera streaming and OBS integration.
7. Phone Camera Studio (AVFoundation capture), multiple devices, and session management.
8. Physical-device end-to-end verification on a real iPhone and Windows PC.

## Platform constraints

- iOS requires the person to approve screen sharing through Apple's system UI.
- DRM-protected content and secure input surfaces may be blanked by the operating system.
- iOS does not provide public APIs for arbitrary mouse/keyboard injection into third-party games.
- The local TCP MVP is not encrypted; use a trusted private Wi-Fi network.
- An unsigned IPA must be signed with a valid Apple development/distribution identity and matching provisioning before normal iPhone installation.
- The Windows EXE is part of a self-contained application folder. Do not run it after separating it from the supporting files in the ZIP.
