param(
    [string]$BuildDir = "build-qt",
    [string]$Version = "",
    [string]$Output = ""
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root
if (-not $Version) {
    $cmakeText = Get-Content (Join-Path $root "CMakeLists.txt") -Raw
    if ($cmakeText -match 'project\(cppterm\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?)') {
        $Version = $Matches[1]
    } else {
        throw "Could not read the project version from CMakeLists.txt; pass -Version explicitly."
    }
}
$verMatch = [regex]::Match($Version, '^(\d+)\.(\d+)\.(\d+)')
if (-not $verMatch.Success) {
    throw "Cannot derive a numeric version from '$Version' for the single-file launcher resources."
}
if (-not $Output) { $Output = "dist\CppTerm-$Version-x64.exe" }
$bin = Join-Path $root $BuildDir
if (-not (Test-Path (Join-Path $bin "cppterm.exe"))) {
    throw "Build the Qt target first: .\scripts\build-qt.ps1"
}
if (-not (Test-Path (Join-Path $bin "platforms\qwindows.dll"))) {
    throw "Missing Qt runtime in $bin (run .\scripts\build-qt.ps1)"
}

# --- locate MSYS2 UCRT64 toolchain to compile the stub + packer -------------------------------
$candidates = @(
    $env:MSYS2_BASH,
    "C:\Users\edom_\scoop\apps\msys2\current\usr\bin\bash.exe",
    "C:\msys64\usr\bin\bash.exe",
    (Get-Command bash -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source)
) | Where-Object { $_ -and (Test-Path $_) }
if (-not $candidates) { throw "MSYS2 bash not found. Set MSYS2_BASH or install MSYS2 under C:\msys64." }
$bash = $candidates[0]
function ConvertTo-MsysPath([string]$Path) {
    $full = [System.IO.Path]::GetFullPath($Path)
    if ($full -match '^([A-Za-z]):\\(.*)$') { return "/" + $Matches[1].ToLowerInvariant() + "/" + ($Matches[2] -replace '\\', '/') }
    return ($full -replace '\\', '/')
}
$rootUnix = ConvertTo-MsysPath $root
$binUnix = ConvertTo-MsysPath $bin

Write-Host "Compiling single-file launcher tools (stub + packer)..."
# Version metadata for the stub comes from the project version resolved above (shared with the
# app's own resource via tools/cppterm.rc.in; the stub only differs in OriginalFilename).
$stubVersionHeader = Join-Path $bin "sfx_stub_version.h"
$stubVersionLines = @(
    "#define CPPTERM_VERSION_MAJOR $($verMatch.Groups[1].Value)"
    "#define CPPTERM_VERSION_MINOR $($verMatch.Groups[2].Value)"
    "#define CPPTERM_VERSION_PATCH $($verMatch.Groups[3].Value)"
    "#define CPPTERM_VERSION_STRING `"$Version`""
)
[System.IO.File]::WriteAllLines($stubVersionHeader, $stubVersionLines, (New-Object System.Text.UTF8Encoding($false)))
$compile = "export MSYSTEM=UCRT64; export PATH=/ucrt64/bin:`$PATH; cd '$rootUnix' || exit 1; " +
    "windres -I '$binUnix' -I . tools/sfx_stub.rc -O coff -o '$binUnix/sfx_stub_res.o' || exit 1; " +
    "g++ -std=c++20 -Os -mwindows -DUNICODE -D_UNICODE -DNOMINMAX -c tools/sfx_stub.cpp -o '$binUnix/sfx_stub.o' || exit 1; " +
    "g++ '$binUnix/sfx_stub.o' '$binUnix/sfx_stub_res.o' -o '$binUnix/sfx_stub.exe' -mwindows -s -static -static-libgcc -static-libstdc++ -llzma || exit 1; " +
    "g++ -std=c++20 -O2 -municode -DUNICODE -D_UNICODE -DNOMINMAX tools/sfx_pack.cpp -o '$binUnix/sfx_pack.exe' -static -static-libgcc -static-libstdc++ -llzma || exit 1"
& $bash -lc $compile
if ($LASTEXITCODE -ne 0) { throw "Failed to compile single-file launcher tools ($LASTEXITCODE)" }
Remove-Item $stubVersionHeader -ErrorAction SilentlyContinue

# --- collect the runtime payload (same files windeployqt deploys; no test executables) -------
$files = New-Object System.Collections.Generic.List[object]
function Add-PayloadFile([string]$full, [string]$rel) {
    $files.Add([pscustomobject]@{ Src = $full; Rel = ($rel -replace '\\', '/') })
}
Add-PayloadFile (Join-Path $bin "cppterm.exe") "cppterm.exe"
Get-ChildItem $bin -Filter *.dll | Where-Object { $_.Name -ne "Qt6Test.dll" } | Sort-Object Name | ForEach-Object {
    Add-PayloadFile $_.FullName $_.Name
}
# Include every Qt plugin/runtime directory windeployqt deployed (platforms, styles, and any
# future plugin dirs such as imageformats/tls/iconengines) so new Qt modules are bundled
# automatically on the next build.
$pluginDirs = Get-ChildItem $bin -Directory | Where-Object {
    $_.Name -notin @("assets", "CMakeFiles", "snaps") -and -not $_.Name.StartsWith(".")
} | Where-Object { Get-ChildItem $_.FullName -Recurse -File -Filter *.dll -ErrorAction SilentlyContinue }
foreach ($dir in $pluginDirs) {
    Get-ChildItem $dir.FullName -Recurse -File -Filter *.dll | Sort-Object FullName | ForEach-Object {
        $rel = $_.FullName.Substring($bin.Length + 1) -replace '\\', '/'
        Add-PayloadFile $_.FullName $rel
    }
}
$assetsDir = Join-Path $bin "assets"
if (-not (Test-Path $assetsDir)) { $assetsDir = Join-Path $root "assets" }
if (-not (Test-Path $assetsDir)) { throw "Missing assets directory" }
Get-ChildItem $assetsDir -Recurse -File | Sort-Object FullName | ForEach-Object {
    $rel = $_.FullName.Substring($assetsDir.Length + 1)
    Add-PayloadFile $_.FullName ("assets/" + $rel)
}

$listPath = Join-Path $bin "sfx_filelist.tsv"
$lines = [string[]]($files | ForEach-Object { "$($_.Src)`t$($_.Rel)" })
[System.IO.File]::WriteAllLines($listPath, $lines, (New-Object System.Text.UTF8Encoding($false)))

$archivePath = Join-Path $bin "sfx_payload.bin"
Remove-Item $archivePath -ErrorAction SilentlyContinue
Write-Host "Compressing $($files.Count) runtime files with LZMA2 + x86 BCJ..."
& (Join-Path $bin "sfx_pack.exe") $archivePath $listPath
if ($LASTEXITCODE -ne 0) { throw "sfx_pack failed ($LASTEXITCODE)" }

# --- footer: compSize (u64 LE), rawSize (u64 LE), bundleId (u64 LE SHA-256 prefix), magic "RTQTSFX2" ---
$archiveBytes = [System.IO.File]::ReadAllBytes($archivePath)
$rawSize = 12
foreach ($f in $files) { $rawSize += 2 + [System.Text.Encoding]::UTF8.GetByteCount($f.Rel) + 8 + (Get-Item $f.Src).Length }
$sha = [System.Security.Cryptography.SHA256]::Create()
$hash = $sha.ComputeHash($archiveBytes)
$bundleId = [BitConverter]::ToUInt64($hash, 0)
$footer = New-Object byte[] 32
[BitConverter]::GetBytes([uint64]$archiveBytes.Length).CopyTo($footer, 0)
[BitConverter]::GetBytes([uint64]$rawSize).CopyTo($footer, 8)
[BitConverter]::GetBytes([uint64]$bundleId).CopyTo($footer, 16)
[System.Text.Encoding]::ASCII.GetBytes("RTQTSFX2").CopyTo($footer, 24)

$stubPath = Join-Path $bin "sfx_stub.exe"
$stubBytes = [System.IO.File]::ReadAllBytes($stubPath)
$outPath = if ([System.IO.Path]::IsPathRooted($Output)) { $Output } else { Join-Path $root $Output }
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $outPath) | Out-Null
$fs = [System.IO.File]::Create($outPath)
try {
    $fs.Write($stubBytes, 0, $stubBytes.Length)
    $fs.Write($archiveBytes, 0, $archiveBytes.Length)
    $fs.Write($footer, 0, $footer.Length)
} finally { $fs.Close() }

Remove-Item $listPath, $archivePath -ErrorAction SilentlyContinue
$outLen = (Get-Item $outPath).Length
Write-Host ("Single-file executable: {0}" -f $outPath)
Write-Host ("  launcher stub  : {0,12:N0} B" -f $stubBytes.Length)
Write-Host ("  xz data        : {0,12:N0} B ({1:N2} MiB) from {2:N2} MiB raw" -f $archiveBytes.Length, ($archiveBytes.Length / 1MB), ($rawSize / 1MB))
Write-Host ("  single .exe    : {0,12:N0} B ({1:N2} MiB), {2} payload files" -f $outLen, ($outLen / 1MB), $files.Count)
Write-Host ("  bundle id      : {0:x16}  ->  %LOCALAPPDATA%\CppTerm\runtime\{0:x16}" -f $bundleId)
