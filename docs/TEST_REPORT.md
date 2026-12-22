# Gem Mirroring — Verification & Test Report

## Current Wi-Fi MVP scope

| Component | Source status | CI verification | Physical device verification |
|---|---|---|---|
| iOS 27 ScreenCaptureKit picker and stream | Implemented | Pending after commit | Not yet run |
| iOS JPEG frame conversion and GEMM packet send | Implemented | Pending after commit | Not yet run |
| Windows TCP receiver and JPEG preview | Implemented | Pending after commit | Not yet run |
| Windows app startup | Smoke test added | Pending after commit | Not yet run |
| USB/usbmuxd, TLS pairing, and auto-discovery | Not implemented | Not started | Not started |
| H.264/HEVC hardware media pipeline and audio | Not implemented | Not started | Not started |
| Recording and virtual camera | Not implemented | Not started | Not started |
| Phone Camera Studio | Not implemented | Not started | Not started |

## Verification policy

A successful compile or simulator test does not prove that the iPhone can stream to a physical Windows PC. The MVP must still be tested end-to-end on the target devices and Wi-Fi network. Do not describe it as hardware-verified until that test has been completed and the observed result is recorded here.

## Required end-to-end test

1. Install a correctly signed iOS build on a physical iPhone running iOS 27+.
2. Extract and launch the complete Windows package.
3. Start the Windows TCP receiver and allow Windows Defender Firewall access on a private network.
4. Enter the Windows PC's IPv4 address on the iPhone.
5. Use Apple's ScreenCaptureKit picker to select Entire Screen.
6. Verify live frames, orientation, connection recovery, stop behavior, and sustained stability.
