# Use the mirrored phone screen as a virtual camera

This guide uses the **screen-mirroring receiver window** as the source. It does not capture the iPhone camera and is not the separate phone-camera product.

## Setup

1. Start ScreenShareReceiver.exe and begin mirroring the iPhone.
2. Install and open OBS Studio.
3. In OBS, add a **Window Capture** source and select the ScreenShare receiver window.
4. Choose **Fit to screen** (or fit the source to your canvas) so the full mirrored display is visible.
5. In OBS, click **Start Virtual Camera**.
6. In Zoom, Discord, Teams or another compatible app, choose **OBS Virtual Camera** as the camera input.

Keep OBS and the ScreenShare receiver running while the camera feed is in use. For best clarity, set the OBS canvas to match the actual resolution shown in the ScreenShare window title.

## What this provides

- Sends the mirrored iPhone display to applications that accept OBS Virtual Camera.
- Allows OBS overlays, scenes and streaming controls.
- Uses OBS's installed virtual-camera driver; Gem Mirroring does not yet install its own Windows virtual-camera driver.
- The video source is the phone's **screen**, not its rear/front camera.
