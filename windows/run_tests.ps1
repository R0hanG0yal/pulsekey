$ErrorActionPreference = "Stop"

$bin = (Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs*" -Recurse -Filter "x86_64-w64-mingw32-g++.exe" -ErrorAction SilentlyContinue | Select-Object -First 1).DirectoryName
if (-not $bin) {
    $cmd = Get-Command "x86_64-w64-mingw32-g++.exe" -ErrorAction SilentlyContinue
    if ($cmd) { $bin = Split-Path $cmd.Source -Parent }
}
if (-not $bin) { throw "x86_64-w64-mingw32-g++.exe not found" }

$gxx = Join-Path $bin "x86_64-w64-mingw32-g++.exe"
$env:PATH = "$bin;$env:PATH"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$testOut = Join-Path $root "build\tests"
New-Item -ItemType Directory -Force $testOut | Out-Null

$flags = @("-std=c++20", "-O2", "-Wall", "-Wextra", "-D_WIN32_WINNT=0x0A00", "-DNTDDI_VERSION=0x0A000000")
$static = @("-static", "-static-libgcc", "-static-libstdc++")

Write-Host "[1/5] Compiling & running C++ crypto/vault + Node interop tests..."
& $gxx @flags "$root\tests\test_crypto_vault.cpp" "$root\common\crypto_cng.cpp" "$root\common\vault.cpp" `
    -o "$testOut\test_crypto_vault.exe" @static -lbcrypt -lcrypt32 -ladvapi32 -lwtsapi32
if ($LASTEXITCODE -ne 0) { throw "Failed compiling test_crypto_vault" }
& "$testOut\test_crypto_vault.exe"
if ($LASTEXITCODE -ne 0) { throw "test_crypto_vault failed" }
node "$root\tests\cross_verify.mjs" "$testOut\test_crypto_vault.exe"
if ($LASTEXITCODE -ne 0) { throw "cross_verify.mjs failed" }

Write-Host "[2/5] Compiling & running C++ LAN + WinHTTP Relay network tests..."
& $gxx @flags "$root\tests\test_network.cpp" "$root\common\ws_network.cpp" "$root\common\crypto_cng.cpp" "$root\common\vault.cpp" `
    -o "$testOut\test_network.exe" @static -lwinhttp -lws2_32 -liphlpapi -lbcrypt -lcrypt32 -ladvapi32 -lwtsapi32
if ($LASTEXITCODE -ne 0) { throw "Failed compiling test_network" }
node "$root\tests\network_verify.mjs" "$testOut\test_network.exe"
if ($LASTEXITCODE -ne 0) { throw "network_verify.mjs failed" }

Write-Host "[3/5] Verifying Credential Provider COM DLL..."
& $gxx @flags -municode "$root\tests\test_cred_provider_com.cpp" `
    -o "$testOut\test_cred_provider_com.exe" @static -lole32 -luuid
if ($LASTEXITCODE -ne 0) { throw "Failed compiling test_cred_provider_com" }
& "$testOut\test_cred_provider_com.exe" "$root\build\PulseKeyCredProvider.dll"
if ($LASTEXITCODE -ne 0) { throw "test_cred_provider_com failed" }

Write-Host "[4/5] Verifying Dashboard QR code generator with ZXing..."
node "$root\tests\verify_qr.mjs"
if ($LASTEXITCODE -ne 0) { throw "verify_qr.mjs failed" }

Write-Host "[5/5] Running full Service + Relay + UnlockPipe E2E test..."
& $gxx @flags -municode -DPULSEKEY_TESTING "$root\service\PulseKeyService.cpp" "$root\common\ws_network.cpp" "$root\common\crypto_cng.cpp" "$root\common\vault.cpp" `
    -o "$testOut\PulseKeyService_test.exe" @static -lwinhttp -lws2_32 -liphlpapi -lbcrypt -lcrypt32 -ladvapi32 -lwtsapi32 -lpowrprof -luuid
if ($LASTEXITCODE -ne 0) { throw "Failed compiling PulseKeyService_test" }
& $gxx @flags -municode "$root\tests\e2e_pipe_harness.cpp" "$root\common\crypto_cng.cpp" "$root\common\vault.cpp" `
    -o "$testOut\e2e_pipe_harness.exe" @static -lbcrypt -lcrypt32 -ladvapi32 -lwtsapi32
if ($LASTEXITCODE -ne 0) { throw "Failed compiling e2e_pipe_harness" }
node "$root\tests\e2e_service_verify.mjs" "$testOut\PulseKeyService_test.exe" "$testOut\e2e_pipe_harness.exe"
if ($LASTEXITCODE -ne 0) { throw "e2e_service_verify.mjs failed" }

Write-Host "ALL_WINDOWS_TESTS_PASSED"
