# Benchmarks — CppTerm (C++ Qt 6) vs RustyTerm v0.2.1

Measured locally on 2026-12-27 on the same Windows x64 PC (AMD GPU, Windows 125 % scaling),
using release artifacts. CppTerm is the Qt 6-only C++ rewrite of RustyTerm v0.2.1; the earlier
Win32/GDI+ legacy build was removed once the project became Qt-only (its historical numbers and
the three-way comparison including Blood are kept in `docs\COMPARISON-BLOOD.md`).
Process/rendering numbers and artifact sizes were refreshed on 2026-12-28 after the QtCore
migration (JSON/base64 via Qt, `QUuid`, `Qt::Key`, no custom `compat.cpp`); the build-time table
below remains the 2026-12-27 isolated-copy comparison.

- **Rust baseline:** `C:\Users\edom_\RustProjects\rustyterm` v0.2.1 (CPU-first Rune UI;
  23,526,912 B = 22.44 MiB packaged release binary, used because the Rust `target\` folder is
  absent).
- **C++ CppTerm build:** `build-qt\cppterm.exe` (GCC 16.2.0, Qt 6.12.1 UCRT64, CMake/Ninja,
  `-O3`, `windeployqt` runtime; default canvas = raster `QWidget` + `QPainter`, optional GPU
  canvas = `QOpenGLWidget` + `QPainter` via `--render gl` / `CPPTERM_RENDER=gl`).
- **Reproduce:** `scripts\bench_qt.ps1` (raw JSON `build-qt\bench-qt.json`, log
  `build-qt\bench-qt.log`). GUI runs are fresh processes with isolated empty `CPPTERM_DATA_DIR`,
  1.8 s settle, 5 memory samples every 250 ms (medians), 4 s idle-CPU window; startup is wall
  time until `MainWindowHandle != 0`.

## Space

| Metric | C++ CppTerm Qt 6 | Rust v0.2.1 |
|---|---:|---:|
| Desktop executable | **2,721,310 B (2.60 MiB)** | 23,526,912 B (22.44 MiB) |
| Single-file bundle (`dist\CppTerm-0.2.1-x64.exe`, LZMA2 + x86 BCJ + launcher) | **25,481,484 B (24.30 MiB, 1 file; 51 payload files)** | 22.44 MiB (single exe) |
| Runtime payload (exe + required DLLs + assets) | **91,832,476 B (87.58 MiB, 53 files incl. `.qt` metadata; 51 distribution files)** | 22.44 MiB (single exe) |
| Source files (app code) | **46 files** (`src/**` + `qt/**`) | 105 files (`apps/**`, `crates/**`) |
| Source lines (non-empty; total in parentheses) | **23,153** (24,584) | 67,236 (71,557) |
| Source bytes (app code) | **949,333 B (0.91 MiB)** | 2,559,835 B (2.44 MiB) |
| Test harness kept in tree | 4 files / 1,551 lines / 73,826 B | colocated in Rust crates |

Qt payload breakdown (largest first): `libicudt79.dll` 32.01 MiB, `Qt6Gui.dll` 10.28,
`Qt6Widgets.dll` 7.47, `Qt6Core.dll` 7.13, `libcrypto-4-x64.dll` 5.41, `libicuin79.dll` 3.04,
`libstdc++-6.dll` 2.54, `libicuuc79.dll` 1.93, `libharfbuzz-0.dll` 1.86, `libsqlite3-0.dll` 1.56,
`libglib-2.0-0.dll` 1.49, `libiconv-2.dll` 1.09, `libzstd.dll` 0.87, `libfreetype-6.dll` 0.77,
`cppterm.exe` 2.60, `platforms\qwindows.dll` 1.49, `styles\qmodernwindowsstyle.dll` 0.29,
`assets/` 1.39, plus ~24 smaller DLLs. A fresh `windeployqt` deploys 33 DLLs.
`windeployqt` runs with `--no-translations --no-system-d3d-compiler --no-opengl-sw
--skip-plugin-types generic,imageformats,iconengines,networkinformation,tls`; `Qt6Network.dll`,
image-format, icon-engine, touch, network-information and TLS plugins, and `libjpeg-8.dll` are
not deployed.

The single-file bundle compresses the 51 runtime files (87.57 MiB raw) with **LZMA2 + x86 BCJ**
(XZ stream, 23.69 MiB) and adds a 0.61 MiB Win32 launcher stub (liblzma static) = **24.30 MiB**.
First launch extracts to `%LOCALAPPDATA%\CppTerm\runtime\<bundle-id>` in ~2.5 s; later launches
skip extraction. This replaced an earlier zlib-based bundle (36.03 MiB) for a 32 % reduction.

Interpretation: CppTerm's Qt exe is 88.4 % smaller than Rust's, but its runtime payload is 3.9x
the Rust single-file exe (1.08x as the single-file LZMA2 bundle). Source is 34.4 % of Rust's
non-empty line count (37.1 % of bytes) after clang-format. The signed auto-updater adds
~0.27 MiB to the executable and no new runtime DLLs (QtCore + libsodium are already linked);
its network/state work runs on a worker thread only on unlock/check/download.

## Process footprint (GUI, idle after settle)

Representative quiet run (2026-12-28, after the QtCore migration; each `bench_qt.ps1` run rewrites
`build-qt\bench-qt.json` and values vary with load). Windows clamped the initial
1280x800 request to a 1022x634 logical window at 125 % scaling in this run, so Qt working-set
values are a few MiB lower than 1280x800 runs (in `docs\COMPARISON-BLOOD.md`: Qt raster
50.23 MiB WS / 50.57 private locked; Qt GL 156–159 MiB WS). Rust column: documented 1280x800
values.

| Scenario / metric | Qt GL (opt-in) | Qt raster (default) | Rust v0.2.1 |
|---|---:|---:|---:|
| **Demo workspace** - working set | 158.6 MiB | **47.1 MiB** | 43.0 MiB |
| Demo workspace - private bytes | 226.4 MiB | 48.0 MiB | 17.3 MiB |
| Demo workspace - peak working set | 163.5 MiB | 47.1 MiB | 43.0 MiB |
| Demo workspace - handles / threads | 456 / 14 | 343 / 10 | 261 / 22 |
| **Live onboarding** - working set | 150.2 MiB | **49.4 MiB** | 41.7 MiB |
| Live onboarding - private bytes | 214.5 MiB | 50.0 MiB | 16.2 MiB |
| Live onboarding - peak working set | 153.8 MiB | 49.4 MiB | 41.7 MiB |
| Live onboarding - handles / threads | 458 / 14 | 344 / 10 | 266 / 27 |
| Live onboarding - GPU-related modules loaded | 6 | 4 | 0 |
| Startup to window - demo | 536.1 ms | 182.6 ms | 28.2 ms |
| Startup to window - live | 564.1 ms | 224.5 ms | 55.0 ms |
| Idle CPU over 4 s - demo | 0.0312 s | 0.0156 s | 0.0000 s |
| Idle CPU over 4 s - live | 0.0625 s | 0.0312 s | 0.0000 s |

Notes:

- **GL mode** loads `opengl32.dll` + `atio6axx.dll` (AMD OpenGL driver); the GPU driver context
  and buffers account for the ~100–110 MiB extra working set over raster. Qt's `Qt6Gui` always
  imports `d3d11/d3d12/dxgi/d3d9` (hence 4 "GPU-related" module names even in raster mode) but
  raster never loads the OpenGL ICD.
- **Raster mode** is the low-RAM Qt canvas (~47–50 MiB WS depending on window size, ~48–51 MiB
  private). Rust is slightly lower still (42–43 MiB WS, 16–17 MiB private).
- **Startup**: Rust ~28–31 ms handle (real window visible ~61–74 ms), Qt raster ~185–206 ms,
  Qt GL ~500–636 ms depending on run; the GL delta is OpenGL context/FBO/swap-chain setup in
  the AMD driver. The default raster canvas is the faster Qt start.
- **Idle CPU** is timer/measurement noise (0–0.08 s over 4 s, <= 2 % of one core); repaint
  happens only when `App::tick()` reports a change or an animation is running.
- Run-to-run numbers vary by a few percent depending on machine load. Earlier runs gave
  raster 47.1–49.8 MiB WS / 48.0–50.6 private, GL 150–162 MiB WS, startup raster 183–225 ms /
  GL 504–636 ms. Memory is stable within a run to ±0.1 MiB.

## Rendering and fluidity

| Measurement | Qt 6 | Rust |
|---|---:|---:|
| Headless paint, all 33 scenes, 1280x800 logical, software `QImage` (60 frames after warm-up) | **median 6.76 ms**, min 2.17, max 9.97 | n/a |
| Headless paint, all 33 scenes, 2560x1600 @2x | median 19.51 ms, min 9.87, max 24.06 | n/a |
| On-screen paint per frame, palette open, 1022x634 logical window at 125 % | **GL 3.98 ms** (`paintGL`), raster 7.35 ms (`paintEvent`) | - |
| On-screen paint per frame (earlier 1280x800 run) | GL 4.26 ms, raster 8.25 ms | - |
| Forced-repaint harness loop rate (limited by `QTest::qWait(16)`'s coarse Windows timer) | ~33–35 fps for both canvases (~101–104 paints / 3.0 s) | - |
| Overlay entrance animation | 170 ms `OutCubic` fade (scrim + dialog via `Gfx::pushLayer`); verified mid-flight pixel change | - |
| Toast entrance animation | 200 ms `OutCubic` fade + 12 px slide; verified mid-flight pixel change | - |
| Headless snapshot, all 33 scenes, 1280x800@2x incl. process start + PNG | median 268.1 ms, min 224.3, max 285.8 in the latest run (358 ms median in an earlier run; load variance) | release has no headless devtools |

The Qt backend repaints only when state changes and caches fonts and `QFontMetricsF`, parsed SVG
icon paths, measured text widths, wrapped layouts and elided strings; rounded rectangles are
drawn directly with `QPainter::drawRoundedRect`. Snapshots are now generated by the Qt backend
(no legacy GDI+ renderer remains). Linux x64 and macOS builds are produced by the release
workflow but were not benchmarked on this Windows machine.

## Build times (measured 2026-12-27, 20:50-21:14, pre-cleanup tree)

Wall-clock time of the full command on isolated copies under
`%TEMP%\opencode\analysis-blood\buildbench\` with no other heavy jobs; full procedure and
caveats in `docs\COMPARISON-BLOOD.md` §7.1. The later cleanup removed dead legacy sources and
does not change the toolchains or build structure. Qt clean builds the 3 CMake test targets and
runs `windeployqt`; incremental = a one-line change in `src\app.cpp`.

| Implementation | Command | Toolchain | Clean | Incremental (semantic) | No changes |
|---|---|---|---:|---:|---:|
| C++ Qt 6 (app + tests + `windeployqt`) | `scripts\build-qt.ps1` | GCC 16.2.0 UCRT64, CMake 4.5.2, Ninja 1.13.2, Qt 6.12.1 | **82.9 s** | **10.7 s** (1 `.cpp`) | 0.9 s |
| Rust release (no devtools) | `cargo build --release --locked --no-default-features -p rustyterm` | cargo/rustc 1.101.0 (`x86_64-pc-windows-gnu`), gcc/windres 16.2.0, `lto=fat`, `opt-level=z`, `strip` | **527.2 s (8m47s)** | **227.6-256.4 s (3m47-4m16s)** (`core/lib.rs` / `main.rs`) | 2.5 s |
| Blood release | `blood build rustyterm.main -o out.exe --release` | Blood 0.0.23, Clang 23.1.7, CRT 14.44 + WinSDK 10.0.26100 | **38.6 s** (cold `--db`; 33.2 s first in copy) | **7.5-7.9 s** (`ui.blood` / `app.blood`) | 4.2 s |
| Blood dev / LTO+z | `--dev` / `--opt z --lto full` | same | 16.4 s (12.85 s warm project) / 71.1 s | 3.7 s (cosmetic change) | - |

Reading the numbers:

- **Clean build:** Blood cold 38.6 s << Qt 82.9 s << Rust 527.2 s (8m47s). Rust takes 6.4x Qt
  and 13.7x Blood; Qt takes ~2.1x Blood. Rust is dominated by 255 units plus the final fat-LTO
  link (~4–5 min of the clean build).
- **Incremental (semantic change):** Blood 7.5–7.9 s < Qt 10.7 s << Rust 227.6–256.4 s.
  Rust's release incremental is slower than a complete clean Blood build (fat-LTO relink of a
  22 MiB exe); the "~9 s incremental" figure sometimes cited for Rust is dev/test only.
- **No-change freshness check:** Qt 0.9 s, Rust 2.5 s, Blood 4.2 s.
- **Caveats:** Cargo used the local crate/Rune cache (no downloads); the fresh Rust exe is
  23,570,432 B (22.48 MiB), 43,520 B larger than the packaged `dist` release; Blood has no
  formal `clean` (an empty `--db` approximates cold; the ~1.2 GiB global cache was untouched).
  The legacy Win32/GDI+ build (117.1 s clean) was removed afterwards.
- **Re-measured after the QtCore migration (2026-12-28):** `scripts\build-qt.ps1 -BuildDir build-clean-bench`
  (configure + all 4 executables + `windeployqt`) took **70.8 s** on the working tree (not an
  isolated copy, so machine load differs from the 82.9 s run above). No compile-time regression
  from replacing the custom JSON/base64/UUID/key-code helpers with QtCore.

## Tests and verification (Qt-only tree)

| Suite | Result |
|---|---|
| `build-qt\core_test.exe` (vault/crypto/keychain/VT/JSON/updater/Ed25519 key format) | 153 ok, `ALL PASSED (0 failures)` |
| `build-qt\live_flow_qt_test.exe` (Qt build, real `dev_server`) | 74 ok, `ALL PASSED (0 failures)` |
| `build-qt\qt_ui_test.exe` (real raster Qt window, Qt input events) | 38 passed, 0 failed |
| `build-qt\qt_ui_test.exe --gl` (real `QOpenGLWidget` window) | 14 passed, 0 failed |
| 33 scene snapshots in `snapshots/` (generated by the Qt backend) | 33/33 rendered, 0 failures |
| Default launch with data migration | `dist\CppTerm-0.2.1-x64.exe` copied `vault.db`/`workspace.json`/`updater-state.json` from `%LOCALAPPDATA%\RustyTerm` to `%LOCALAPPDATA%\CppTerm` and showed the locked vault |
| Single-file LZMA bundle | Copy in an empty folder extracted 51 files on first run, opened the demo window, and `--scene sftp --snap` produced a 2560x1600 PNG |

The Rust `target\` directory is not present on this machine, so `dev_server.exe` was rebuilt as
the `rustyterm-ssh` release example from the original Rust sources in a temporary Cargo copy
(`%TEMP%\opencode\cppterm\rust-src`) and passed to `scripts\test_qt.ps1 -DevServer`.

## Interpretation

- **Fluidity:** Qt's paint costs fit a 60 fps budget at normal scaling (6.76 ms median at 1x;
  GL 3.98–4.26 ms/frame on screen). The GPU canvas is ~1.9x cheaper per on-screen frame than
  raster but costs ~3x the working set and ~0.3–0.4 s extra startup on this AMD machine.
- **RAM:** raster Qt is the low-RAM choice (~47–50 MiB WS / ~48–51 MiB private, within ~5–7 MiB
  WS of Rust), GL is 150–162 MiB WS.
- **Space:** CppTerm trades a 2.60 MiB executable for an 87.58 MiB runtime payload (ICU ~37 MiB
  + Qt ~25 MiB + system/3rd-party libs), or a 24.30 MiB single-file LZMA2 bundle — roughly the
  size of the 22.44 MiB Rust single exe. Reaching much below ~24 MiB requires a custom
  static/minimal Qt build without ICU.
- **Honest caveats:** Linux/macOS builds run in GitHub Actions and were not benchmarked or
  manually exercised locally; the GPU measurement is
  specific to one AMD driver; the forced window-repaint harness is limited by `QTest::qWait`'s
  coarse Windows timer, so only per-frame paint times (not max fps) should be read from it; and
  the Rust baseline is CPU-first Rune, not a GPU UI toolkit.
