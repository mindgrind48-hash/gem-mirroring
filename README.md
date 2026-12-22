# Gem Mirroring

Gem Mirroring is a local-network iPhone-to-Windows screen preview.

## Clean Wi-Fi MVP

The rewrite branch implements one narrow path:

- iPhone app: iOS 27+ and Apple's system ScreenCaptureKit sharing picker.
- Capture: full-display frames converted to JPEG, capped at 1280 pixels on the longest edge and 15 FPS.
- Transport: TCP on the local network, port 49000.
- Frame format: 4-byte unsigned big-endian JPEG length followed by that JPEG image.
- Windows app: WinUI receiver that reads complete frames and displays them.

The MVP intentionally does not use the broader GEMM H.264/HEVC transport specification. This avoids describing JPEG preview frames as GEMM video access units.

## Build and test

GitHub Actions builds and tests the Windows receiver and, when a GitHub-hosted Xcode 27 runner is available, builds/tests the iOS app and packages an unsigned IPA.

A successful CI build is not proof of end-to-end operation. Physical iPhone-to-Windows testing is still required.

## Setup

See docs/WIFI_MIRRORING_MVP.md.

## Roadmap

USB, TLS pairing, Bonjour discovery, H.264/HEVC, audio, recording, virtual-camera output, and Phone Camera Studio are future work and are not included in this MVP.
