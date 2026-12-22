# iOS Screen Capture

The rewrite targets iOS 27 or later and uses Apple's ScreenCaptureKit APIs in the app process.

The app presents SCContentSharingPicker.shared, registers as an SCContentSharingPickerObserver, receives the selected SCContentFilter, and starts an SCStream. The stream's screen output is converted to JPEG frames and sent to the Windows PC.

The app declares:

- NSScreenCaptureUsageDescription for the system screen-recording permission prompt.
- UIBackgroundModes with screen-capture so full-display streaming can continue when the app is not frontmost.
- NSLocalNetworkUsageDescription for the local TCP connection.

Apple's iOS sample for ScreenCaptureKit requires iOS 27 or later and demonstrates the system picker, observer registration, and SCStream.startCapture() flow:
https://developer.apple.com/documentation/screencapturekit/capturing-screen-content-on-ios

The old ReplayKit broadcast extension is not part of this rewrite. Audio capture, H.264/HEVC encoding, and USB transport are not implemented.
