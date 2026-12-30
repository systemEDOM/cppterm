param(
    [string]$BuildDir = "build-qt",
    [string]$DevServer = "C:\Users\edom_\RustProjects\rustyterm\target\debug\examples\dev_server.exe",
    [int]$Port = 2222,
    [switch]$SkipGl
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root
$bin = Join-Path $root $BuildDir
$env:PATH = "$bin;$env:PATH"
$failures = 0

Write-Host "== Core tests (vault, crypto, keychain, VT, JSON, Ed25519 key) =="
& (Join-Path $bin "core_test.exe")
if ($LASTEXITCODE -ne 0) { $failures++ }

Write-Host "== Key import parser test =="
& (Join-Path $bin "key_import_test.exe")
if ($LASTEXITCODE -ne 0) { $failures++ }

Write-Host "== Qt GUI smoke test (raster canvas) =="
& (Join-Path $bin "qt_ui_test.exe")
if ($LASTEXITCODE -ne 0) { $failures++ }

if (-not $SkipGl) {
    Write-Host "== Qt GUI smoke test (OpenGL / GPU canvas) =="
    & (Join-Path $bin "qt_ui_test.exe") --gl
    if ($LASTEXITCODE -ne 0) { $failures++ }
}

if (Test-Path $DevServer) {
    Write-Host "== Qt live flow test (real dev_server on 127.0.0.1:$Port) =="
    $log = Join-Path $env:TEMP "cppterm_qt_devserver.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    $env:DEV_SSH_PORT = "$Port"
    $srv = Start-Process -FilePath $DevServer -RedirectStandardOutput $log -WindowStyle Hidden -PassThru
    try {
        $ready = $false
        for ($i = 0; $i -lt 60; $i++) {
            Start-Sleep -Milliseconds 100
            if ((Test-Path $log) -and (Select-String -Path $log -Pattern "READY" -Quiet)) { $ready = $true; break }
        }
        if (-not $ready) { throw "dev_server didn't become ready (see $log)" }
        & (Join-Path $bin "live_flow_qt_test.exe")
        if ($LASTEXITCODE -ne 0) { $failures++ }
    } finally {
        if ($srv -and -not $srv.HasExited) { Stop-Process -Id $srv.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:DEV_SSH_PORT -ErrorAction SilentlyContinue
    }
} else {
    Write-Warning "dev_server not found at $DevServer - skipping live flow test."
}

if ($failures -gt 0) { throw "$failures Qt test target(s) failed." }
Write-Host "All Qt test targets passed."
