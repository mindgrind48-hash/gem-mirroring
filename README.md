# Gem Mirroring

**Gem Mirroring** is an independent iPhone-to-Windows 11 screen mirroring, low-latency gameplay capture, screen recording, virtual webcam, and standalone Phone Camera Studio suite.

> **Project Isolation Notice:** Gem Mirroring is a completely separate repository and codebase. It does not share code, build artifacts, or configuration with `Gem Camera`.

## Target Reference Environment

* **iPhone:** iPhone 17 Pro Max, iOS 27.3 (USB-C and local Wi-Fi)
* **Windows PC:** Windows 11 Pro, AMD Ryzen 9 9900X3D, NVIDIA RTX 5070, 32 GB DDR5-6000

## Milestone 1 Status (Foundation Only)

This repository currently contains **Milestone 1**:
* Repository structure for iOS (`Swift`/`SwiftUI`, `ReplayKit` Broadcast Upload Extension, `PhoneCameraStudio` module, shared `GEMM v1` Swift Package) and Windows (`C#`/`.NET 8`/`WinUI 3`, native `C++20` media engine, Windows Media Foundation Virtual Camera module).
* Authoritative technical feasibility and iOS 27.3 limitations documentation.
* `GEMM v1` binary packet specification and JSON Schemas.
* Cross-language `GEMM v1` binary packet codec implementations (`Swift`, `C#`, `C++20`) and unit test suites.
* GitHub Actions CI workflows for protocol validation, Windows builds/tests, and iOS builds/tests.

Screen capture, camera streaming, USB/Wi-Fi transport, NVDEC/NVENC pipelines, WASAPI mixing, and virtual camera streaming are **not yet implemented** in Milestone 1 and will be built in subsequent milestones. See [`docs/TEST_REPORT.md`](docs/TEST_REPORT.md) for exact verification status.

## Documentation Index

* [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — End-to-end system, media, transport, and security architecture
* [`docs/TECHNICAL_FEASIBILITY.md`](docs/TECHNICAL_FEASIBILITY.md) — Capability matrix (`VERIFIED`, `NEEDS PROTOTYPE`, `UNSUPPORTED`)
* [`docs/IOS_LIMITATIONS.md`](docs/IOS_LIMITATIONS.md) — iOS 27.3 ReplayKit deprecation, ScreenCaptureKit, memory caps, BGMI audio, and control restrictions
* [`docs/WINDOWS_BUILD.md`](docs/WINDOWS_BUILD.md) — Local Windows 11 build prerequisites and macOS/Xcode CI signing guide
* [`docs/KNOWN_LIMITATIONS.md`](docs/KNOWN_LIMITATIONS.md) — Documented engineering and platform constraints
* [`docs/TEST_REPORT.md`](docs/TEST_REPORT.md) — Honest implementation, compilation, unit test, and hardware verification ledger
* [`protocol/Documentation/GEMM_V1_SPEC.md`](protocol/Documentation/GEMM_V1_SPEC.md) — `GEMM v1` wire protocol specification
