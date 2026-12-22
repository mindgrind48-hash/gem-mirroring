# iOS Screen Capture Support

## iOS 27 and later

Gem Mirroring uses Apple's ScreenCaptureKit framework on iOS 27+.

- The app presents SCContentSharingPicker.shared so the person can select Entire Screen.
- The selected SCContentFilter is used to create an SCStream.
- Screen frames arrive through SCStreamOutput and are sent to the Windows receiver.
- The app declares the screen-capture background mode so full-display capture can continue while the app is not frontmost.
- The iOS system owns the capture permission and selection UI; Gem Mirroring does not bypass it.

Apple's iOS 27 sample and API documentation are the authoritative reference:
https://developer.apple.com/documentation/screencapturekit/capturing-screen-content-on-ios

## Current MVP limitations

The current implementation converts screen pixel buffers to JPEG and sends up to 15 FPS over local TCP. Audio capture, VideoToolbox H.264/HEVC encoding, USB transport, and hardware-accelerated encoding/decoding are not implemented yet.

ReplayKit Broadcast Upload Extension files are not used by the iOS 27 MVP. Apple's current documentation marks the old ReplayKit broadcast picker and sample-handler path as deprecated/no longer supported on iOS 27.
