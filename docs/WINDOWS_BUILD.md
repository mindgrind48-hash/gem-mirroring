# Build, Setup & Verification Guide

## 1. Windows 11 Build & Run (.NET 10 + C++20)

### Prerequisites
- **.NET 10 SDK** (`10.0.x`, x64)
- **Visual Studio 2022/2026** (C++ x64 build tools, Windows 11 SDK `10.0.22621.0+`, CMake 3.25+)
- **FFmpeg 8.1 LGPL Shared (`BtbN/FFmpeg-Builds` `ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip`)**
- **Apple Devices** app from Microsoft Store (provides `usbmuxd` on `127.0.0.1:27015` for USB mirroring)

### Local Build & Test Commands
```powershell
# 1. Run .NET 10 unit tests
dotnet test windows/Tests/GemMirroring.Core.Tests/GemMirroring.Core.Tests.csproj -c Release --verbosity normal

# 2. Build Native D3D11/FFmpeg DLL + GoogleTests
cmake -S windows/GemMirroring.Native -B build/native -A x64 -DFFMPEG_DIR="C:\path\to\ffmpeg-8.1" -DBUILD_TESTING=ON
cmake --build build/native --config Release
ctest --test-dir build/native -C Release --output-on-failure

# 3. Build Windows 11 Virtual Camera COM DLL
cmake -S windows/GemMirroring.VirtualCam -B build/vcam -A x64
cmake --build build/vcam --config Release

# 4. Publish self-contained win-x64 WPF executable
dotnet publish windows/GemMirroring.UI/GemMirroring.UI.csproj -c Release -r win-x64 --self-contained true -p:Platform=x64 -o dist/GemMirroring-Windows-x64
```

### Windows 11 Virtual Camera Registration
1. Extract the `GemMirroring-Windows-x64` package.
2. Right-click PowerShell → **Run as Administrator** (or click **Register (Admin)** inside `GemMirroring.exe`).
3. Run `.\Register-VirtualCam.ps1`. It copies `GemMirroring.VirtualCam.dll` to `C:\Program Files\GemMirroring\VirtualCam\`, configures `LOCAL SERVICE` ACLs on `C:\ProgramData\GemMirroring\`, unblocks files, and registers via `regsvr32`.
4. Click **Start Virtual Cam** inside `GemMirroring.exe` — select **Gem Mirroring Camera** in OBS Studio (*Video Capture Device*), Discord, Zoom, Teams, Chrome, or Windows Camera.

### OBS Studio Setup (3 Universal Options)
1. **Native Virtual Camera:** Add *Video Capture Device* → select **Gem Mirroring Camera** (works in OBS and any video app).
2. **Borderless Pop-Out (`GemMirroring OBS Feed`):** Choose canvas preset (`1920×1080`, `1440×2560` vertical, `3840×2160`) and background (`Black`, `Chroma Green`, `Magenta`), click **Open OBS Feed Window**, then add *Window Capture* (`Windows 10/11 WGC`) in OBS.
3. **Zero-Black-Screen Browser/Media Source:** Click **Start HTTP MJPEG (:18080)**, add a **Browser Source** pointing to `http://127.0.0.1:18080/` (or **Media Source** -> `http://127.0.0.1:18080/stream.mjpg`).

## 2. iOS 27.3 Sideloading (`GemMirroring-unsigned.ipa`)
1. Download `GemMirroring-unsigned.ipa` from the `Build iOS Unsigned IPA` GitHub Actions workflow (`runs-on: xcode-27`).
2. Sign & install onto your iPhone 17 Pro Max (iOS 27.3) using **Sideloadly**, **AltStore**, **SideStore**, or Xcode with your Apple ID / Apple Developer certificate (uses only **1 App ID** slot because the app has no embedded extension).
3. Accept Local Network, Camera, Microphone, and Screen Capture permissions on first launch, and tap **Trust** when connecting over USB.
