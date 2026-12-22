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

# Unblock and copy DLL + any MSVC/native deps to a machine-readable Program Files path
# so Windows Frame Server (Local Service / Local System) never hits Access Denied.
Get-ChildItem -Path $SourceDir -Filter "*.dll" | Unblock-File -ErrorAction SilentlyContinue
Copy-Item -Path $SourceDll -Destination (Join-Path $InstallDir "GemMirroring.VirtualCam.dll") -Force

# Grant FrameServer (LOCAL SERVICE) & SYSTEM read+execute on InstallDir and read+write on SharedDataDir
& icacls $InstallDir /grant "NT AUTHORITY\LOCAL SERVICE:(OI)(CI)RX" "NT AUTHORITY\SYSTEM:(OI)(CI)F" "BUILTIN\Users:(OI)(CI)RX" | Out-Null
& icacls $SharedDataDir /grant "NT AUTHORITY\LOCAL SERVICE:(OI)(CI)M" "NT AUTHORITY\SYSTEM:(OI)(CI)F" "BUILTIN\Users:(OI)(CI)M" | Out-Null

$InstalledDll = Join-Path $InstallDir "GemMirroring.VirtualCam.dll"
Unblock-File -Path $InstalledDll -ErrorAction SilentlyContinue

$Regsvr = Join-Path $env:WINDIR "System32\regsvr32.exe"
& $Regsvr /s $InstalledDll
if ($LASTEXITCODE -ne 0) {
    throw "regsvr32 failed for $InstalledDll (exit code $LASTEXITCODE)."
}

Write-Host "Registered Gem Mirroring Virtual Camera from: $InstalledDll"
Write-Host "Shared frame directory prepared: $SharedDataDir"
