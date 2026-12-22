#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"

$InstallDir = Join-Path $env:ProgramFiles "GemMirroring\VirtualCam"
$InstalledDll = Join-Path $InstallDir "GemMirroring.VirtualCam.dll"
$Regsvr = Join-Path $env:WINDIR "System32\regsvr32.exe"

if (Test-Path $InstalledDll) {
    & $Regsvr /u /s $InstalledDll
    if ($LASTEXITCODE -ne 0) {
        throw "regsvr32 /u failed for $InstalledDll (exit code $LASTEXITCODE)."
    }
    Remove-Item -Path $InstalledDll -Force -ErrorAction SilentlyContinue
}

Write-Host "Unregistered Gem Mirroring Virtual Camera."
