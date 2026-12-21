# Build, Environment & Signing Guide (Windows 11 + macOS/Xcode)

## 1. Windows 11 Build Prerequisites (Local PC)

Target hardware: Windows 11 Pro (x64), AMD Ryzen 9 9900X3D, NVIDIA RTX 5070, 32 GB DDR5.

### Required Tooling
1. **Visual Studio 2022 (17.10+) or Visual Studio 2026** with workloads:
   * *Desktop development with C++* (MSVC v143+ x64 build tools, CMake tools for Windows)
   * *.NET desktop development*
   * *Windows application development* (WinUI 3 / Windows App SDK 1.6+)
2. **.NET 8 SDK** (`8.0.x`, x64)
3. **Windows 11 SDK** (`10.0.22621.0` or newer — required for `mfvirtualcamera.h` and `mfsensorgroup.lib`)
4. **CMake 3.25+**
5. **Apple Devices (Microsoft Store) or iTunes for Windows** — required at runtime in Milestone 4+ to provide the Apple Mobile Device Service (`usbmuxd`) USB transport layer.
6. **Future Milestones (M2/M5):** `vcpkg` packages for FFmpeg (with D3D11VA/NVDEC/NVENC enabled), OpenSSL 3.x, and libopus.

### Local Build Commands (Milestone 1)

~~~powershell
# 1. Build C# libraries and run xUnit protocol tests
dotnet test windows/Tests/GemMirroring.Core.Tests/GemMirroring.Core.Tests.csproj -c Release

# 2. Build WinUI 3 scaffold (x64)
dotnet build windows/GemMirroring.UI/GemMirroring.UI.csproj -c Release -p:Platform=x64

# 3. Build Native C++20 engine scaffold and run GoogleTest suite
cmake -S windows/GemMirroring.Native -B windows/GemMirroring.Native/build -G "Visual Studio 17 2022" -A x64
cmake --build windows/GemMirroring.Native/build --config Release
ctest --test-dir windows/GemMirroring.Native/build -C Release --output-on-failure

# 4. Build Virtual Camera COM module scaffold
cmake -S windows/GemMirroring.VirtualCam -B windows/GemMirroring.VirtualCam/build -G "Visual Studio 17 2022" -A x64
cmake --build windows/GemMirroring.VirtualCam/build --config Release
~~~

### Virtual Camera Registration Note (Milestone 6+)
* `GemMirroring.VirtualCam.dll` will register as an in-proc COM server (`regsvr32` / MSI installer) requiring **Administrator privileges once** during installation or uninstallation.
* Once registered, starting/stopping the virtual camera via `MFCreateVirtualCamera` runs from standard user mode on a background worker thread (never the WinUI 3 UI thread).

---

## 2. iOS Build & Signing Guide (For Windows Developers)

**Windows cannot natively run Xcode or compile/sign iOS `.ipa` binaries.** All iOS compilation requires macOS with Xcode.

### Option A: GitHub Actions macOS Runners (Primary CI Workflow)
* This repository uses `ios/project.yml` (`XcodeGen`) and `.github/workflows/ci-ios.yml` on `macos-15`.
* Every push compiles the Swift Package tests (`swift test`) and runs an unsigned `xcodebuild` verification automatically without owning a Mac.
* For signed `.ipa` generation in Milestone 9, store your Apple Distribution/Development `.p12` certificate and `.mobileprovision` profiles in GitHub Actions Encrypted Secrets.

### Option B: Cloud Mac / Physical Mac
* Recommended during Milestone 3–7 when profiling the 50 MB Broadcast Upload Extension memory budget in Xcode Instruments or testing live USB debugging against your iPhone 17 Pro Max.

### Free vs. Paid Apple Signing Comparison

| Aspect | Free Apple ID (Personal Team) | Paid Apple Developer Program ($99/year) |
|---|---|---|
| **Certificate Expiration** | **7 days** (requires weekly re-signing via Xcode/AltStore/Sideloadly) | **1 year** (Development / Ad-Hoc) or **90 days** (TestFlight) |
| **App ID Limit** | Max **3 active app IDs** per device (Main App + Broadcast Extension uses **2 of 3** slots) | Unlimited development IDs |
| **App Groups & Extensions** | Limited; requires consistent bundle ID prefix and manual profile refresh | Full support for App Groups, Broadcast Upload Extensions, Local Network, and CI signing |
| **Distribution** | Personal device testing only | TestFlight + clean GitHub Actions signed `.ipa` artifacts |
