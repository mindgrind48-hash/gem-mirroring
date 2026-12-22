# Test and Verification Report

## Current rewrite

| Area | Automated verification | Physical verification |
|---|---|---|
| Swift JPEG frame-prefix encoder | XCTest included; awaiting Xcode 27 runner | Not run |
| ScreenCaptureKit picker and capture | iOS simulator/device build required | Not run |
| Windows JPEG frame parser | xUnit tests included | Not run |
| Windows WinUI receiver | Build and startup smoke test in CI | Not run |
| iPhone-to-Windows stream | Not covered by CI | Not run |

## Required hardware test

1. Install a correctly signed iOS build on an iPhone running iOS 27+.
2. Extract and launch the complete Windows ZIP.
3. Start the receiver and allow its private-network firewall rule.
4. Enter the PC IPv4 address in the iPhone app and approve Entire Screen.
5. Confirm that the Windows preview updates continuously for at least five minutes.
6. Rotate the iPhone, lock/unlock it, stop/start sharing, and disconnect/reconnect Wi-Fi.
7. Record observed resolution, frame rate, dropped frames, and any errors here.

Do not mark the system hardware-verified until this test passes on a real iPhone and Windows PC.
