# Technical Feasibility Matrix (iOS 27.3 + Windows 11 Pro)

| Capability | Status | Engineering Basis |
|---|---|---|
| Full-display capture via `ScreenCaptureKit` (`SCStream`) | **VERIFIED** | Native iOS 27+ API (`SCContentSharingPicker`), in-process with `UIBackgroundModes`: `screen-capture` + `audio`. |
| Hardware H.264 / HEVC via `VideoToolbox` | **VERIFIED** | `VTCompressionSession` (`RealTime=true`, `AllowFrameReordering=false`, Annex-B). |
| 4K/60fps Multi-Lens Webcam (`AVCaptureSession`) | **VERIFIED** | `AVCaptureDevice.DiscoverySession` + validated `videoSupportedFrameRateRanges`. |
| 3-Mic Selector + Voice Isolation Prompt | **VERIFIED** | `AVAudioSession.availableInputs` / `dataSources` + `AVCaptureDevice.showSystemUserInterface(.microphoneModes)`. |
| USB `usbmuxd` Tunnel (`127.0.0.1:27015` → `:55555`) | **NEEDS HARDWARE TEST** | Standard Apple Devices `usbmuxd` plist Connect protocol; auto-retries across Trust/unlock cycles. |
| GPU Decode (`D3D11VA`/`NVDEC`) + Single-Pass HLSL Transform | **VERIFIED** | FFmpeg `AV_HWDEVICE_TYPE_D3D11VA` sharing `ID3D11Device` with DXGI Flip-Model SwapChain. |
| Windows 11 `MFCreateVirtualCamera` (`NV12` + `RGB32`) | **VERIFIED** | Zero-ATL WRL COM Media Source with `IMFDXGIDeviceManager` GPU path + CPU fallback; Program Files + ProgramData ACLs. |
| Fixed-Canvas MP4 Recording across Orientation Changes | **VERIFIED** | Encodes rendered fixed-canvas BGRA frames via `h264_nvenc` / `h264_mf` + AAC audio. |
