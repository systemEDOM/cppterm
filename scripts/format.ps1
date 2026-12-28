param(
    [switch]$Check
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root

$candidates = @(
    $env:CLANG_FORMAT,
    (Get-Command clang-format -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source),
    "C:\laragon\bin\python\python-3.10\Scripts\clang-format.exe",
    "$env:APPDATA\Python\Python310\Scripts\clang-format.exe",
    "C:\Users\edom_\scoop\apps\msys2\current\ucrt64\bin\clang-format.exe",
    "C:\Program Files\LLVM\bin\clang-format.exe"
) | Where-Object { $_ -and (Test-Path $_) }
if (-not $candidates) {
    throw "clang-format not found. Install it with 'python -m pip install clang-format' or set CLANG_FORMAT."
}
$clangFormat = $candidates[0]

$files = @(Get-ChildItem src, qt, tests, tools -Recurse -File -Include *.cpp, *.h | Sort-Object FullName)
if ($files.Count -eq 0) { throw "No C++ sources found under src/, qt/, tests/, tools/." }

if ($Check) {
    & $clangFormat --dry-run --Werror @($files.FullName)
    if ($LASTEXITCODE -ne 0) { throw "Formatting check failed. Run .\scripts\format.ps1 to fix." }
    Write-Host "Formatting OK: $($files.Count) files match .clang-format."
} else {
    & $clangFormat -i @($files.FullName)
    if ($LASTEXITCODE -ne 0) { throw "clang-format failed ($LASTEXITCODE)." }
    Write-Host "Formatted $($files.Count) C++ files with $clangFormat"
}
