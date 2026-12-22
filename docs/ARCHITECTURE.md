# Gem Mirroring — System Architecture (`MCST` v2)

## 1. End-to-End Media Pipeline

```text
+------------------------------------------------------------------------+
| iPhone 17 Pro Max (iOS 27.3)                                           |
|                                                                        |
|  [Screen Mirroring: ScreenCaptureKit]   [4K Webcam: AVCaptureSession]  |
|   - SCContentSharingPicker + SCStream    - Wide / Ultra / Tele / Front |
|   - AVAudioSession (.playAndRecord)      - Validated FPS ranges        |
|   - SCStreamFrameInfo.videoOrientation   - Main-thread orientation     |
|   - App Audio + Mic (3-Mic + VPIO)       - Mirror selfie flag          |
|                 \                                  /                   |
|                  v                                v                    |
|         [VideoToolbox VTCompressionSession] (H.264 / HEVC, 0 B-frames) |
|         [PcmAudioNormalizer -> Interleaved S16LE]                      |
|                                 |                                      |
|                                 v                                      |
|         [MCST v2 Packetizer: 24B Big-Endian !4sBBHHHIQ]                |
|             /                                         \                |
|   [USB NWListener :55555]                   [Wi-Fi TCP :55556 / UDP]   |
+---------------|---------------------------------------|----------------+
                | USB-C (Apple Devices usbmuxd :27015)  | LAN (:55557 QR)
+---------------|---------------------------------------|----------------+
| Windows 11 Pro (x64, RTX 5070, .NET 10 WPF + Native C++20)             |
|                                                                        |
|  [GemMirroring.Networking (.NET 10)]                                   |
|   - UsbmuxdWatcher (:27015 -> :55555) + Wi-Fi TcpListener (:55556)     |
|   - Hybrid USB-priority failover + up to 128 concurrent sockets        |
|                                 |                                      |
|                                 v                                      |
|  [GemMirroring.Native (D3D11 + FFmpeg 8.1 D3D11VA/NVDEC + NVENC)]      |
|   - Single-pass HLSL shader (BT.709 NV12->RGB + rotate/flip/scale)     |
|   - Fixed-canvas MP4 Recorder (h264_nvenc / h264_mf / mpeg4)           |
|                                 |                                      |
|        +------------------------+------------------------+             |
|        v                        v                        v             |
|  [WPF HwndHost]        [GemMirroring OBS Feed]    [MF Virtual Camera]  |
|  (Studio Shell)        (Borderless 1440x2560)     (NV12+RGB32 COM DLL) |
|                        [HTTP MJPEG :18080]        [Dual WASAPI Mixer]  |
+------------------------------------------------------------------------+
```

## 2. Design Guarantees
1. **Zero On-Device Pixel Rotation:** iOS encodes raw `CVPixelBuffer`s directly and sends the 2-bit `CGImagePropertyOrientation` rotation in `MCST` `flags`. Windows performs a single GPU shader transform.
2. **No ATL in C++:** `GemMirroring.Native` and `GemMirroring.VirtualCam` use raw COM / WRL only (`windows-latest` VS 2026 safe).
3. **Frame Server Safety:** `Register-VirtualCam.ps1` installs `GemMirroring.VirtualCam.dll` to `C:\Program Files\GemMirroring\VirtualCam\` and stores `vcam_frame.shm` in `C:\ProgramData\GemMirroring\` with explicit `LOCAL SERVICE` ACLs.
4. **WPF Airspace Safety:** All WPF buttons, sliders, and panels are docked strictly outside `D3dViewportHost` (`HwndHost`).
