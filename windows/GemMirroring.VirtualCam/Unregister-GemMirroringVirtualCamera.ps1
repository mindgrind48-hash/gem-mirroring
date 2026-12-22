#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"
$Dll = Join-Path $PSScriptRoot "GemMirroring.VirtualCam.dll"
if (-not (Test-Path $Dll)) { throw "Virtual camera DLL not found: $Dll" }
$Regsvr = Join-Path $env:WINDIR "System32\regsvr32.exe"
& $Regsvr /u /s $Dll
if ($LASTEXITCODE -ne 0) { throw "Could not unregister the Gem Mirroring Media Foundation source (exit $LASTEXITCODE)." }
Write-Host "Gem Mirroring screen-source unregistered."
