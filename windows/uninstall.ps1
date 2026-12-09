$ErrorActionPreference = "Stop"
$mgr = "C:\Program Files\PulseKey\PulseKeyManager.exe"
if (!(Test-Path $mgr)) {
    $root = Split-Path -Parent $MyInvocation.MyCommand.Path
    $mgr = Join-Path $root "build\PulseKeyManager.exe"
}
if (!(Test-Path $mgr)) {
    throw "PulseKeyManager.exe not found."
}
$p = Start-Process -FilePath $mgr -ArgumentList "--elevated-uninstall" -Verb RunAs -Wait -PassThru
if ($p.ExitCode -ne 0) {
    throw "Uninstall failed with exit code $($p.ExitCode)"
}
Write-Host "PulseKey service and Credential Provider unregistered."
