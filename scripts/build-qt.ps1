param(
    [string]$BuildDir = "build-qt",
    [switch]$Debug,
    [switch]$Reconfigure,
    [switch]$Run
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root

# Locate MSYS2 bash (the UCRT64 Qt 6 / GCC 16 toolchain lives under <msys2>\ucrt64).
$candidates = @(
    $env:MSYS2_BASH,
    "C:\Users\edom_\scoop\apps\msys2\current\usr\bin\bash.exe",
    "C:\msys64\usr\bin\bash.exe",
    (Get-Command bash -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source),
    "C:\Program Files\Git\bin\bash.exe"
) | Where-Object { $_ -and (Test-Path $_) }
if (-not $candidates) {
    throw "MSYS2 bash not found. Install MSYS2 (e.g. 'scoop install msys2') or set MSYS2_BASH to its usr\bin\bash.exe."
}
$bash = $candidates[0]

function ConvertTo-MsysPath([string]$Path) {
    $full = [System.IO.Path]::GetFullPath($Path)
    if ($full -match '^([A-Za-z]):\\(.*)$') { return "/" + $Matches[1].ToLowerInvariant() + "/" + ($Matches[2] -replace '\\', '/') }
    return ($full -replace '\\', '/')
}

$rootUnix = ConvertTo-MsysPath $root
$buildUnix = ConvertTo-MsysPath (Join-Path $root $BuildDir)
$buildType = if ($Debug) { "Debug" } else { "Release" }
$jobs = [Math]::Max(1, [Environment]::ProcessorCount - 1)
$needConfigure = $Reconfigure -or -not (Test-Path (Join-Path $root "$BuildDir\build.ninja"))

$script = "export MSYSTEM=UCRT64; export PATH=/ucrt64/bin:`$PATH; cd '$rootUnix' || exit 1; "
if ($needConfigure) {
    $script += "cmake -S . -B '$buildUnix' -G Ninja -DCMAKE_BUILD_TYPE=$buildType -DCMAKE_PREFIX_PATH=/ucrt64 || exit 1; "
}
$script += "cmake --build '$buildUnix' -j $jobs"

Write-Host "Building Qt 6 target in $BuildDir ($buildType) with MSYS2 UCRT64..."
& $bash -lc $script
if ($LASTEXITCODE -ne 0) { throw "Qt build failed ($LASTEXITCODE)" }
$exe = Join-Path $root "$BuildDir\cppterm.exe"
if (Test-Path $exe) {
    $size = (Get-Item $exe).Length
    Write-Host ("Built {0} ({1:N0} bytes / {2:N2} MiB)" -f $exe, $size, ($size / 1MB))
} else {
    throw "Build finished but $exe was not produced."
}
if ($Run) { & $exe }
