$ErrorActionPreference = "Stop"

function Find-WinLibsBin {
    $pkg = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs*" -Recurse -Filter "x86_64-w64-mingw32-g++.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($pkg) { return $pkg.DirectoryName }
    $cmd = Get-Command "x86_64-w64-mingw32-g++.exe" -ErrorAction SilentlyContinue
    if ($cmd) { return Split-Path $cmd.Source -Parent }
    throw "Could not find x86_64-w64-mingw32-g++.exe (WinLibs x64 MinGW-w64)."
}

$bin = Find-WinLibsBin
$gxx = Join-Path $bin "x86_64-w64-mingw32-g++.exe"
$env:PATH = "$bin;$env:PATH"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$out = Join-Path $root "build"
New-Item -ItemType Directory -Force $out | Out-Null

$commonFlags = @("-std=c++20", "-O2", "-Wall", "-Wextra", "-D_WIN32_WINNT=0x0A00", "-DNTDDI_VERSION=0x0A000000")
$staticFlags = @("-static", "-static-libgcc", "-static-libstdc++")

Write-Host "Building PulseKeyCredProvider.dll (x64)..."
& $gxx -shared @commonFlags `
    "$root\cred-provider\PulseKeyCredProvider.cpp" `
    "$root\cred-provider\PulseKeyCredProvider.def" `
    "$root\common\crypto_cng.cpp" `
    "$root\common\vault.cpp" `
    -o "$out\PulseKeyCredProvider.dll" `
    @staticFlags -lole32 -luuid -lsecur32 -lcredui -lshlwapi -lgdi32 -luser32 -lbcrypt -lcrypt32 -ladvapi32 -lwtsapi32
if ($LASTEXITCODE -ne 0) { throw "Failed building PulseKeyCredProvider.dll" }

Write-Host "Building PulseKeyService.exe (x64)..."
& $gxx @commonFlags -municode `
    "$root\service\PulseKeyService.cpp" `
    "$root\common\ws_network.cpp" `
    "$root\common\crypto_cng.cpp" `
    "$root\common\vault.cpp" `
    -o "$out\PulseKeyService.exe" `
    @staticFlags -lwinhttp -lws2_32 -liphlpapi -lbcrypt -lcrypt32 -ladvapi32 -lwtsapi32 -lpowrprof -luuid
if ($LASTEXITCODE -ne 0) { throw "Failed building PulseKeyService.exe" }

Write-Host "Building PulseKeyManager.exe (x64)..."
& $gxx @commonFlags -municode -mwindows `
    "$root\desktop-ui\PulseKeyManager.cpp" `
    "$root\common\crypto_cng.cpp" `
    "$root\common\vault.cpp" `
    -o "$out\PulseKeyManager.exe" `
    @staticFlags -lws2_32 -lshell32 -luser32 -lgdi32 -lbcrypt -lcrypt32 -ladvapi32 -lwtsapi32 -lole32
if ($LASTEXITCODE -ne 0) { throw "Failed building PulseKeyManager.exe" }

Write-Host "Build succeeded! Binaries in: $out"
Get-ChildItem $out -Include *.exe,*.dll | Select-Object Name, Length
