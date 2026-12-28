param(
    [string]$BuildDir = "build-qt",
    [int]$BenchFrames = 60
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root
$bin = Join-Path $root $BuildDir
$exe = Join-Path $bin "cppterm.exe"
if (-not (Test-Path $exe)) { throw "Build the Qt target first: .\scripts\build-qt.ps1" }
$env:PATH = "$bin;$env:PATH"
$results = [ordered]@{ measured_at = (Get-Date).ToString("s"); build = $BuildDir }

function Get-Median([double[]]$Values) {
    if ($null -eq $Values -or $Values.Count -eq 0) { return 0.0 }
    $sorted = @($Values | Sort-Object)
    $mid = [int][Math]::Floor($sorted.Count / 2)
    if ($sorted.Count % 2 -eq 1) { return [double]$sorted[$mid] }
    return ([double]$sorted[$mid - 1] + [double]$sorted[$mid]) / 2.0
}

# cppterm.exe is a GUI-subsystem binary, so PowerShell's & operator does not capture its stdout.
function Invoke-ExeCapture([string]$FilePath, [string[]]$Arguments) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FilePath
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    if ($Arguments -and $Arguments.Count -gt 0) {
        $psi.Arguments = ($Arguments | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
    }
    $p = [System.Diagnostics.Process]::Start($psi)
    $out = $p.StandardOutput.ReadToEnd()
    $err = $p.StandardError.ReadToEnd()
    $p.WaitForExit()
    return $out
}

function Measure-Gui([string]$Label, [string[]]$ExtraArgs, [hashtable]$EnvVars) {
    $saved = @{}
    foreach ($k in $EnvVars.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, "Process")
        [Environment]::SetEnvironmentVariable($k, $EnvVars[$k], "Process")
    }
    $p = $null
    try {
        if ($ExtraArgs -and $ExtraArgs.Count -gt 0) { $p = Start-Process -FilePath $exe -ArgumentList $ExtraArgs -PassThru }
        else { $p = Start-Process -FilePath $exe -PassThru }
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        while ($sw.Elapsed.TotalSeconds -lt 15) {
            Start-Sleep -Milliseconds 10
            $p.Refresh()
            if ($p.HasExited) { break }
            if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break }
        }
        $startupMs = $sw.Elapsed.TotalMilliseconds
        if ($p.HasExited) { throw "$Label exited before showing a window (code $($p.ExitCode))" }
        Start-Sleep -Milliseconds 1800
        $ws = @(); $priv = @()
        for ($i = 0; $i -lt 5; $i++) {
            $p.Refresh()
            $ws += [double]$p.WorkingSet64
            $priv += [double]$p.PrivateMemorySize64
            Start-Sleep -Milliseconds 250
        }
        $p.Refresh()
        $peak = [double]$p.PeakWorkingSet64
        $handles = $p.HandleCount
        $threads = $p.Threads.Count
        $modules = @($p.Modules | ForEach-Object { $_.ModuleName })
        $gpu = @($modules | Where-Object { $_ -match '^(opengl32|d3d11|d3d12|dxgi|d3d9|vulkan|atio6axx|nvoglv64|ig\w*icd)' }).Count
        $c0 = $p.TotalProcessorTime
        Start-Sleep -Milliseconds 4000
        $p.Refresh()
        $c1 = $p.TotalProcessorTime
        $r = [ordered]@{
            startup_ms = [Math]::Round($startupMs, 1)
            ws_mib = [Math]::Round((Get-Median $ws) / 1MB, 2)
            private_mib = [Math]::Round((Get-Median $priv) / 1MB, 2)
            peak_ws_mib = [Math]::Round($peak / 1MB, 2)
            handles = $handles
            threads = $threads
            gpu_modules = $gpu
            idle_cpu_4s = [Math]::Round(($c1 - $c0).TotalSeconds, 4)
        }
        Write-Host ("{0,-22} startup={1,7:N1} ms  WS={2,6:N1} MiB  priv={3,6:N1} MiB  peak={4,6:N1} MiB  h/t={5}/{6}  gpuMods={7}  idleCPU4s={8:N4}s" -f $Label, $r.startup_ms, $r.ws_mib, $r.private_mib, $r.peak_ws_mib, $r.handles, $r.threads, $r.gpu_modules, $r.idle_cpu_4s)
        return $r
    } finally {
        if ($p -and -not $p.HasExited) {
            $p.CloseMainWindow() | Out-Null
            if (-not $p.WaitForExit(1200)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
        }
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], "Process") }
    }
}

Write-Host "== GUI process footprint (idle after 1.8 s settle) =="
$tmpRoot = Join-Path $env:TEMP "cppterm-qt-bench"
if (Test-Path $tmpRoot) { Remove-Item -Recurse -Force $tmpRoot }
New-Item -ItemType Directory -Force -Path $tmpRoot | Out-Null
$results.gui = [ordered]@{}
$results.gui.demo_gl = Measure-Gui "demo / gl" @("--demo", "--render", "gl") @{}
$results.gui.demo_raster = Measure-Gui "demo / raster" @("--demo", "--render", "raster") @{}
$results.gui.live_gl = Measure-Gui "live / gl" @("--render", "gl") @{ CPPTERM_DATA_DIR = (Join-Path $tmpRoot "live-gl") }
$results.gui.live_raster = Measure-Gui "live / raster" @("--render", "raster") @{ CPPTERM_DATA_DIR = (Join-Path $tmpRoot "live-raster") }
Remove-Item -Recurse -Force $tmpRoot -ErrorAction SilentlyContinue

Write-Host ""
Write-Host "== Headless paint cost (software QImage, $BenchFrames frames after 2 warm-up) =="
$scenes = @((Invoke-ExeCapture $exe @("--list-scenes")) -split "\r?\n" | Where-Object { $_.Trim() })
$results.paint = [ordered]@{}
foreach ($scale in 1, 2) {
    $rows = @()
    foreach ($s in $scenes) {
        $out = (Invoke-ExeCapture $exe @("--scene", $s, "--bench-frames", "$BenchFrames", "--scale", "$scale", "--size", "1280x800"))
        if ($out -match 'avg_ms=([0-9.]+) cpu_ms=([0-9.]+)') {
            $rows += [pscustomobject]@{ scene = $s; avg_ms = [double]$Matches[1]; cpu_ms = [double]$Matches[2] }
        }
    }
    $avgs = @($rows | ForEach-Object { $_.avg_ms })
    $summary = [ordered]@{
        scenes = $rows.Count
        median_ms = [Math]::Round((Get-Median $avgs), 2)
        min_ms = [Math]::Round(($avgs | Measure-Object -Minimum).Minimum, 2)
        max_ms = [Math]::Round(($avgs | Measure-Object -Maximum).Maximum, 2)
        per_scene = $rows
    }
    $results.paint["scale$scale"] = $summary
    Write-Host ("scale={0}x  scenes={1}  median={2:N2} ms  min={3:N2} ms  max={4:N2} ms" -f $scale, $summary.scenes, $summary.median_ms, $summary.min_ms, $summary.max_ms)
}

Write-Host ""
Write-Host "== On-screen window paint (palette open, 1280x800 logical window) =="
$results.window = [ordered]@{}
foreach ($mode in @(@{ name = "raster"; args = @("--bench") }, @{ name = "gl"; args = @("--gl", "--bench") })) {
    $testExe = Join-Path $bin "qt_ui_test.exe"
    if (-not (Test-Path $testExe)) { continue }
    $line = & $testExe @($mode.args) 2>$null | Select-Object -Last 1
    if ($line -match 'window=(\d+)x(\d+) paints=(\d+) wall_ms=(\d+) avg_paint_ms=([0-9.]+) fps=([0-9.]+)') {
        $results.window[$mode.name] = [ordered]@{
            window = "$($Matches[1])x$($Matches[2])"
            paints = [int]$Matches[3]
            wall_ms = [int]$Matches[4]
            avg_paint_ms = [double]$Matches[5]
            fps = [double]$Matches[6]
        }
        Write-Host ("mode={0,-6} window={1} paints={2} avgPaint={3:N2} ms fps={4:N1}" -f $mode.name, $results.window[$mode.name].window, $results.window[$mode.name].paints, $results.window[$mode.name].avg_paint_ms, $results.window[$mode.name].fps)
    }
}

Write-Host ""
Write-Host "== Headless snapshot wall time (all scenes, 1280x800 @2x) =="
$snapDir = Join-Path $bin "snaps\bench"
New-Item -ItemType Directory -Force -Path $snapDir | Out-Null
$snapTimes = @()
foreach ($s in $scenes) {
    $png = Join-Path $snapDir "$s.png"
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $exe
    $psi.Arguments = "--scene $s --snap `"$png`" --size 1280x800 --scale 2"
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $p = [System.Diagnostics.Process]::Start($psi)
    $p.WaitForExit() | Out-Null
    $sw.Stop()
    if ($p.ExitCode -eq 0 -and (Test-Path $png)) { $snapTimes += $sw.Elapsed.TotalMilliseconds }
}
$results.snapshot = [ordered]@{
    runs = $snapTimes.Count
    median_ms = [Math]::Round((Get-Median $snapTimes), 1)
    min_ms = [Math]::Round(($snapTimes | Measure-Object -Minimum).Minimum, 1)
    max_ms = [Math]::Round(($snapTimes | Measure-Object -Maximum).Maximum, 1)
    bytes_median = [Math]::Round((Get-Median @(Get-ChildItem $snapDir -Filter *.png | ForEach-Object { [double]$_.Length })), 0)
}
Write-Host ("snapshots={0}  median={1:N1} ms  min={2:N1} ms  max={3:N1} ms" -f $results.snapshot.runs, $results.snapshot.median_ms, $results.snapshot.min_ms, $results.snapshot.max_ms)
Remove-Item -Recurse -Force $snapDir -ErrorAction SilentlyContinue

Write-Host ""
Write-Host "== Sizes =="
$payload = @()
$payload += Get-Item $exe
$payload += Get-ChildItem $bin -Filter *.dll | Where-Object { $_.Name -ne "Qt6Test.dll" }
foreach ($d in "platforms", "styles", "assets", ".qt") {
    $p = Join-Path $bin $d
    if (Test-Path $p) { $payload += Get-ChildItem $p -Recurse -File -ErrorAction SilentlyContinue }
}
$exeSize = (Get-Item $exe).Length
$payloadSize = ($payload | Measure-Object -Property Length -Sum).Sum
$results.size = [ordered]@{
    exe_bytes = $exeSize
    exe_mib = [Math]::Round($exeSize / 1MB, 2)
    payload_files = $payload.Count
    payload_bytes = $payloadSize
    payload_mib = [Math]::Round($payloadSize / 1MB, 2)
}
Write-Host ("exe={0:N0} B ({1:N2} MiB)  runtime payload={2:N0} B ({3:N2} MiB, {4} files)" -f $exeSize, ($exeSize / 1MB), $payloadSize, ($payloadSize / 1MB), $payload.Count)

$jsonPath = Join-Path $bin "bench-qt.json"
$results | ConvertTo-Json -Depth 6 | Set-Content -Path $jsonPath -Encoding UTF8
Write-Host ""
Write-Host "Wrote $jsonPath"
