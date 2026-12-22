#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"

$SourceDir = $PSScriptRoot
$SourceDll = Join-Path $SourceDir "GemMirroring.VirtualCam.dll"
if (-not (Test-Path $SourceDll)) {
    throw "GemMirroring.VirtualCam.dll not found next to Register-VirtualCam.ps1: $SourceDll"
}

$InstallDir = Join-Path $env:ProgramFiles "GemMirroring\VirtualCam"
$SharedDataDir = Join-Path $env:ProgramData "GemMirroring"
New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
New-Item -ItemType Directory -Force -Path $SharedDataDir | Out-Null

# Unblock and install GemMirroring.VirtualCam.dll strictly inside C:\Program Files\GemMirroring\VirtualCam\
# so Windows Frame Server (Local Service / Local System) can load it without user-profile ACL errors.
Get-ChildItem -Path $SourceDir -Filter "*.dll" | Unblock-File -ErrorAction SilentlyContinue
$InstalledDll = Join-Path $InstallDir "GemMirroring.VirtualCam.dll"
Copy-Item -Path $SourceDll -Destination $InstalledDll -Force
Unblock-File -Path $InstalledDll -ErrorAction SilentlyContinue

# Grant LOCAL SERVICE and SYSTEM read+execute on InstallDir, and read on SharedDataDir;
# grant interactive Users read+execute on InstallDir and modify/write only on C:\ProgramData\GemMirroring\.
& icacls $InstallDir /grant "NT AUTHORITY\LOCAL SERVICE:(OI)(CI)RX" "NT AUTHORITY\SYSTEM:(OI)(CI)RX" "BUILTIN\Users:(OI)(CI)RX" | Out-Null
if ($LASTEXITCODE -ne 0) { throw "icacls failed for $InstallDir (exit code $LASTEXITCODE)." }

& icacls $SharedDataDir /grant "NT AUTHORITY\LOCAL SERVICE:(OI)(CI)R" "NT AUTHORITY\SYSTEM:(OI)(CI)R" "BUILTIN\Users:(OI)(CI)M" | Out-Null
if ($LASTEXITCODE -ne 0) { throw "icacls failed for $SharedDataDir (exit code $LASTEXITCODE)." }

$Regsvr = Join-Path $env:WINDIR "System32\regsvr32.exe"
& $Regsvr /s $InstalledDll
if ($LASTEXITCODE -ne 0) {
    throw "regsvr32 failed for $InstalledDll (exit code $LASTEXITCODE)."
}

Write-Host "Registered Gem Mirroring Virtual Camera strictly from: $InstalledDll"
Write-Host "Shared frame directory prepared: $SharedDataDir"
