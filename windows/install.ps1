# Run as Administrator (or launches elevated UAC prompt automatically via PulseKeyManager.exe)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $root "build"
$mgr = Join-Path $buildDir "PulseKeyManager.exe"
if (!(Test-Path $mgr)) {
    & (Join-Path $root "build.ps1")
}
Get-Process -Name "PulseKeyManager" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
$p = Start-Process -FilePath $mgr -ArgumentList "--elevated-install=`"$buildDir`"" -Verb RunAs -Wait -PassThru
if ($p.ExitCode -ne 0) {
    throw "Installation failed with exit code $($p.ExitCode)"
}
Write-Host "PulseKey installed & started! Launching PulseKeyManager..."
Start-Process -FilePath "C:\Program Files\PulseKey\PulseKeyManager.exe"
