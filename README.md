# Gem Mirroring

Gem Mirroring is an iPhone-to-Windows screen-mirroring project.

## Current implementation: Wi-Fi screen-mirroring MVP

The active MVP targets iOS 27 or later and Windows 11 x64:

- The iPhone uses Apple's ScreenCaptureKit system sharing picker to request full-display capture.
- Captured frames are converted to JPEG and sent over a local TCP connection.
- The Windows WinUI 3 app listens on TCP port 49000 and displays received frames.
- Both devices must be connected to the same Wi-Fi network.

### First MVP limitations

This first end-to-end implementation is intentionally narrow: up to 1280 pixels on the longest edge, 15 FPS, JPEG video only. It does not yet implement audio, USB/usbmuxd, TLS pairing, H.264/HEVC hardware encoding, NVDEC/NVENC, recording, virtual-camera output, or Phone Camera Studio. It is not yet validated on physical iPhone/Windows hardware.

## Build status

GitHub Actions verifies protocol tests, iOS simulator/device builds, Windows compilation, and Windows app startup. A green build is not a substitute for an end-to-end test with a physical iPhone and Windows PC.

## Documentation

- docs/WIFI_MIRRORING_MVP.md — setup and MVP limits
- docs/ARCHITECTURE.md — planned full architecture
- docs/KNOWN_LIMITATIONS.md — implementation gaps
- docs/TEST_REPORT.md — verification ledger
- protocol/Documentation/GEMM_V1_SPEC.md — packet framing
