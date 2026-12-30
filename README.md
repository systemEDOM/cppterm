# CppTerm — C++ reimplementation of RustyTerm (Qt 6, Windows / Linux / macOS)

**CppTerm** is a from-scratch **C++20** reimplementation of the RustyTerm v0.2.1 desktop
application (`C:\Users\edom_\RustProjects\rustyterm`), built as a standalone local project with
no git repository and no dependency on Cargo or Rune at runtime. The project was previously
called "RustyTerm C++"; it now lives in `C:\Users\edom_\CLionProjects\cppterm` with its own
`CppTerm` branding, executable, data directory and documentation. The original Rust tree was
left untouched so both applications can be built, run, and compared side by side.

The application is **Qt 6 Widgets only** (the earlier Windows-only front-end was removed so the
codebase is cross-platform): a raster `QWidget` canvas is the default because it renders on
every desktop/session with the lowest RAM and fastest startup, and a **GPU-backed
`QOpenGLWidget` canvas** (`--render gl` / `CPPTERM_RENDER=gl`) is available with automatic
fallback to raster. Both use `QPainter`, native window / IME / clipboard / file dialogs / system
theme, a brand-navy native title bar (Windows 11 DWM), high-DPI scaling and entrance animations.
The Navy & Azure design and the complete vault, SSH, SFTP, forwarding and export functionality
are preserved.

## Quick start (Qt 6 build, Windows)

```powershell
cd C:\Users\edom_\CLionProjects\cppterm

# Configure + build build-qt\cppterm.exe (MSYS2 UCRT64: Qt 6.12, GCC 16.2, CMake, Ninja)
.\scripts\build-qt.ps1

# Run (default: live mode against %LOCALAPPDATA%\CppTerm or CPPTERM_DATA_DIR)
.\build-qt\cppterm.exe

# Synthetic demo workspace, without touching any vault
.\build-qt\cppterm.exe --demo
.\build-qt\cppterm.exe --scene workspace

# Default is the raster QWidget canvas (lowest RAM, fastest startup, no GPU dependency).

# Optional GPU-backed QOpenGLWidget canvas (falls back to raster if no frame gets presented)
.\build-qt\cppterm.exe --render gl
$env:CPPTERM_RENDER = "gl"; .\build-qt\cppterm.exe

# Real-window screenshot after 700 ms, and headless scene snapshots
.\build-qt\cppterm.exe --demo --shot window.png
.\build-qt\cppterm.exe --scene sftp --snap out.png --size 1280x800 --scale 2
.\build-qt\cppterm.exe --list-scenes
.\build-qt\cppterm.exe --help
```

### Single-file executable (solo quiero el .exe)

`build-qt\cppterm.exe` is the normal build output and needs its sibling DLLs, Qt plugins and
`assets/` folder; copying only that `.exe` elsewhere will not start. To distribute or move
CppTerm as **one file**, run:

```powershell
.\scripts\pack_single_exe.ps1
# -> dist\CppTerm-0.2.5-x64.exe  (single self-contained launcher)
```

The single exe embeds the whole deployed Qt runtime (51 files / 87.57 MiB raw) compressed with
**LZMA2 + x86 BCJ** (XZ stream, 23.69 MiB) plus a 0.61 MiB Win32 launcher stub (liblzma linked
statically; only system DLLs imported). On first launch it extracts the runtime to
`%LOCALAPPDATA%\CppTerm\runtime\<bundle-id>\` (~2.5 s, ~92 MiB on disk) and starts `cppterm.exe`
with the same arguments; later launches reuse that folder and skip extraction. The bundle id is
a hash of the payload, so a rebuilt single exe extracts a fresh runtime without clobbering an
older one. Launching the single exe from an empty folder and passing `--scene`, `--snap`,
`--shot`, `--render gl`, etc. was verified. The Windows-only Qt payload means the single file is
Windows x64; Linux and macOS builds are published as separate release assets (see below and
`docs/UPDATER.md`).

Why not smaller: the Qt payload is dominated by ICU (`libicudt79.dll` 32 MiB) and Qt 6 DLLs
(~25 MiB). Reaching significantly below ~24 MiB would require a custom static/minimal Qt build
without ICU, which is out of scope for this local rewrite.

### Windows Qt build requirements

MSYS2 installed under Scoop (`scoop install msys2`) or `C:\msys64` (or set `MSYS2_BASH` to its
`usr\bin\bash.exe`). Install the UCRT64 packages:

```bash
pacman -S mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-libsodium mingw-w64-ucrt-x86_64-sqlite3 \
  mingw-w64-ucrt-x86_64-libssh2 mingw-w64-ucrt-x86_64-openssl \
  mingw-w64-ucrt-x86_64-zlib mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

`scripts\build-qt.ps1` runs CMake/Ninja with the UCRT64 Qt 6 installation, then `windeployqt` deploys the
Qt runtime and copies the MinGW C/C++ runtime and `assets/` next to `cppterm.exe`. The build is
CMake-only: `CMakeLists.txt` is shared by all platforms.

### Linux build (built and smoke-tested in GitHub Actions)

```bash
sudo apt install build-essential cmake ninja-build pkg-config qt6-base-dev qt6-qpa-plugins \
  libgl1-mesa-dev libsodium-dev libsqlite3-dev libssh2-1-dev libssl-dev zlib1g-dev
cmake -S . -B build-qt -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-qt -j
./build-qt/cppterm
```

Qt 6.2 or newer is required (Ubuntu 24.04's Qt 6.4 is sufficient). With Qt 6.5+ the app also
follows live OS light/dark changes (`QStyleHints::colorSchemeChanged`); older Qt falls back to
palette luminance.

### macOS build (built in GitHub Actions)

```bash
brew install cmake ninja pkg-config qt libsodium sqlite libssh2 openssl@3
export PKG_CONFIG_PATH="$(brew --prefix libsodium)/lib/pkgconfig:$(brew --prefix sqlite)/lib/pkgconfig:$(brew --prefix libssh2)/lib/pkgconfig:$(brew --prefix openssl@3)/lib/pkgconfig"
cmake -S . -B build-qt -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix openssl@3)" \
  -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
cmake --build build-qt -j
open build-qt/cppterm.app
```

## What is implemented

- **Qt 6 Widgets front-end** (`src/platform/qt/`): raster `QWidget` canvas by default (works on every
  desktop/session, lowest RAM, fastest startup) and an optional GPU-backed `QOpenGLWidget`
  canvas painted through `QPainter` (vsync swap interval 1), selected by `--render gl` or
  `CPPTERM_RENDER=gl`. If OpenGL cannot initialize or no frame gets presented, the app falls
  back to raster automatically. The 33 demo scenes render identically at 2x through the same
  paint code.
- **Native desktop integration**: Qt window with native frame and icon, brand-navy native
  caption bar (`#003473`, light text/glyphs via Windows 11 DWM `DWMWA_CAPTION_COLOR` /
  `DWMWA_TEXT_COLOR` and immersive-dark-mode fallback on older Windows; no-op on other OSes),
  high-DPI scaling (`PassThrough`), IME composition commit (`QInputMethodEvent`), clipboard via
  `QClipboard`, native save dialog for exports, `QDesktopServices` for URLs, system light/dark
  theme with live change notifications, I-beam cursor over text fields, AltGr-safe text entry,
  Ctrl+V/C/X shortcuts in focused inputs, and a `Qt::PreciseTimer`-driven 16 ms poll that only
  repaints when `App::tick()` reports a change.
- **Fluid animations**: scope overlays and dialogs fade in (170 ms, `OutCubic`, via
  `Gfx::pushLayer` alpha); toasts fade and slide in (200 ms, 12 px). Headless snapshots render
  at `overlayAnim = toastAnim = 1.0` for determinism. Hover states and scrolling update
  immediately without waiting for the poll timer.
- **33 demo scenes**: every scene from the Rust `scenes.rs` list renders headlessly at
  1280x800@2x into `snapshots/` with the same layout, tokens, fonts and icons as the original,
  now carrying CppTerm branding: onboarding/locked (with errors), workspace (dark/light), empty
  session/hosts, split terminal, SFTP and empty folder, host editor (edit/new/errors), keychain
  (list/generate/import), known hosts (list/delete confirm), unknown host key / key mismatch
  modals, snippets, forwarding (list/new rule), import/export (pick/preview/done/export-ready/
  plain), settings, command palette (empty and quick-connect), and the Split menu.
- **Real local vault** (`src/persistence/vault.cpp`): SQLite schema `user_version = 2` (WAL, FK,
  `secure_delete`); Argon2id parameters (64 MiB, 3 iterations, 1 lane) and the
  XChaCha20-Poly1305 sealed-blob layout/AAD stay compatible with RustyTerm vaults. Existing v1
  `vault.db` files open and migrate automatically (legacy rows with the same `hostname:port`
  merge into one host with one identity per user); v2 adds separate `hosts` and `host_identities`
  tables, so CppTerm-created v2 vaults are CppTerm-only. Host passwords, private keys and
  passphrases are sealed per field.
  - Data directory: `%LOCALAPPDATA%\CppTerm` (Windows), `$XDG_DATA_HOME/CppTerm` or
    `~/.local/share/CppTerm` (Linux), `~/Library/Application Support/CppTerm` (macOS), or
    `CPPTERM_DATA_DIR` anywhere.
  - **Automatic migration**: on first launch, if CppTerm's default directory has no `vault.db`
    but the pre-rename `RustyTerm` directory has one, `vault.db` (+ WAL/SHM), `workspace.json`
    and `updater-state.json` are copied to `CppTerm`. An explicit `CPPTERM_DATA_DIR` is never
    migrated.
  - Device unlock uses Windows Credential Manager on Windows, keeping the credential target
    `RustyTerm:vault:<vault_id>` so vaults created by the original Rust app still unlock with
    their saved device key; POSIX builds use a per-user `0600` file under the data directory.
- **Real SSH terminal** (`src/core/ssh.cpp`, `src/core/vt.cpp`): libssh2 (OpenSSL backend)
  password, private-key and agent authentication; mandatory host-key verification (TOFU dialog
  for unknown keys, hard block on mismatches); PTY shell; built-in VT emulator with UTF-8/wide
  chars, 16/256/24-bit colors, bold/italic/underline/inverse/strike/dim, alternate screen,
  scrollback, cursor styles, DECCKM, bracketed paste, resize, OSC 0/2 title capture and ignored
  OSC 52/8; modern-only KEX/cipher/MAC/host-key algorithm preferences. Socket code runs on WinSock
  or POSIX sockets through `src/core/net_compat.h`.
- **Real SFTP** in the Files dock / full SFTP view: local + remote listings, navigation, refresh,
  new folder, rename, delete, upload/download via `.part` + rename. Transfers run asynchronously
  in worker sessions with live progress and cancel (the UI stays responsive), including in-app
  Local <-> Remote row drag & drop and OS file drops from Explorer/Finder onto the Remote pane.
- **Multi-user hosts**: the sidebar has one entry per server (`hostname:port`) with one or more
  identities (SSH user + password, SSH key or agent), edited as a user list in the host editor.
  Opening the same host+user reuses that user's existing tab; another user opens a new tab. Tabs,
  workspace restore, SFTP and forwarding follow the selected identity.
- **Real local port forwarding (`-L`)**: one TCP listener per running local rule; each accepted
  client opens an authenticated direct-tcpip channel through the connected host.
- **Encrypted and plaintext export v1**: same envelope, field ordering, AAD, Argon2id and
  base64 rules as the Rust app; the `rustyterm-export` envelope format id and AAD are kept
  unchanged for interoperability with existing exports, while new exports use the `.cppterm`
  extension. Exports default to `Documents\CppTerm\<name>.cppterm` (headless) or the native
  save dialog (GUI).
- **Live vault-backed CRUD**: hosts with multiple identities, inline groups, generated Ed25519
  OpenSSH keys, known hosts, snippets, forwarding rules, settings and workspace layout are
  persisted to the vault / `workspace.json`. Restored tabs come back disconnected and reconnect
  without re-prompting for a trusted key.
- **OpenSSH key import**: choose an existing private key file or scan `~/.ssh`; the key type,
  public key, SHA256 fingerprint and sibling `.pub` comment are derived automatically, and
  passphrase-protected keys store that passphrase sealed in the vault.
- **Live UI polish**: toasts, theme switching, settings persistence, workspace restore, SFTP
  dock at >= 1100 pt, modal scrims, keyboard navigation in overlays, palette quick-connect,
  copy/paste shortcuts, snippet paste/run over SSH, and the Rust-to-C++ command naming model.
- **Signed auto-updates** (`src/core/updater.*`, Settings -> Updates, Windows x64): after vault
  unlock it checks `github.com/systemEDOM/cppterm` Releases at most once per 24 hours (opt-out),
  verifies the Ed25519 signature over `SHA256SUMS.txt` before downloading, checks the payload
  SHA-256, stages it next to the executable and offers **Restart now** (with session
  confirmation) or applies it at the next launch; unconfirmed updates roll back. Releases are
  produced for Windows x64, Linux x64 and macOS by tag-driven GitHub Actions; the signing secret
  and release contract are documented in `docs/UPDATER.md`. Linux/macOS use the published manual
  downloads.

See `docs/PARITY.md` for the full feature matrix and the honest list of remaining gaps in live
mode (notably: export import wizard is demo-only while export is real, no jump-host chains yet,
no dynamic `-D`/remote `-R` forwarding, master-password change is not in live Settings yet, and
generated keys are unencrypted; imported encrypted keys keep their passphrase sealed).

## Qt front-end details

| Piece | File | Notes |
|---|---|---|
| Window + CLI | `src/platform/qt/main_qt.cpp` | `QApplication`, raster/`QOpenGLWidget` selection (raster default, GL opt-in) with watchdog fallback, 16 ms `PreciseTimer`, theme change tracking, brand-navy title bar, diagnostics log, `--scene`, `--snap`, `--shot`, `--bench-frames`, `--size`, `--scale`, `--demo`, `--live`, `--render`. |
| Canvas + controller | `src/platform/qt/app_qt.h` | Maps Qt mouse/wheel/key/IME events to `Ui`/`App`, drives `QVariantAnimation` overlay/toast transitions, I-beam cursor, render loop. Reused by `tests/qt_ui_test.cpp`. |
| Qt `Gfx` backend | `src/platform/qt/gfx_qt.cpp` | `QPainter` implementation of the shared `Gfx` API: bundled font loading, point-size mapping for fractional pixel sizes, wrapping/ellipsis, cached fonts/metrics/SVG paths/text layouts/elisions, direct `drawRoundedRect`, PNG export. |
| Qt platform layer | `src/platform/qt/platform_qt.cpp` | Clipboard, paths, system theme, native file dialogs, URL opening, Windows title-bar colouring (DWM). |
| Application | `src/app/*` | `App` state/controller, actions, live vault/SSH/SFTP wiring, state types (`app.*`, `live.*`, `actions.cpp`, `state.h`). |
| Models | `src/models/*` | One header per entity (`host.h` with `Host` + `HostIdentity`, `group.h`, `ssh_key.h`, `known_host.h`, `snippet.h`, `port_forward.h`, `file_entry.h`), `demo_data.h` + `demo_seed.cpp`, `demo_terminal.*`; `model.h` is an umbrella include. No SQL/UI. |
| Persistence | `src/persistence/*` | Plain SQL split by aggregate: `vault.{h,cpp}` lifecycle/schema v2 + v1→v2 migration/sealing, `vault_read.cpp`, `vault_hosts.cpp` (hosts + host identities), `vault_keys.cpp`, `vault_content.cpp`, `vault_workspace.cpp`, `vault_sql.{h,cpp}` (private Stmt/helpers); plus `vault_crypto.*`, `credential_store.*`, `win_utf8.h`. |
| Core engine | `src/core/*` | libssh2 SSH/SFTP (`ssh`), VT emulator (`vt`), Qt JSON/UTF-8 helpers (`json`), signed auto-updater (`updater`), OpenSSH key import/`~/.ssh` scan (`key_import`), POSIX/WinSock compatibility (`net_compat.h`). |
| UI | `src/ui/*` | Immediate-mode widgets (`ui.*`, `icons.*`) and every screen/overlay (`auth`, `shell`, `terminal_view`, `sftp`, `palette`, etc.). |
| Platform | `src/platform/*` | Design tokens (`theme.h`), `Gfx` drawing interface (`gfx.h`), platform abstraction (`platform.h`); Qt 6 implementation in `src/platform/qt/`. |

**First-frame reliability (black-window fix):** the default raster canvas paints through Qt's
normal backing store and has no OpenGL dependency. For the opt-in GL canvas, some drivers leave
the first swap of a `QOpenGLWidget` buffered when the initial expose races with context
creation, which looks like a black window on launch. After `show()` the app schedules repaints at
0/80/250 ms, and in GL mode a 900 ms watchdog checks `QOpenGLWidget::frameSwapped`; if no frame
was actually presented it transparently rebuilds the window on the raster canvas. Every launch
also writes startup/canvas/title-bar/paint diagnostics to `%TEMP%\cppterm-ui.log` (Qt warnings
included) to debug any black-window report.

Cross-platform source notes:

- `src/core/net_compat.h` — WinSock / BSD socket shim used by `ssh.cpp`.
- `src/persistence/vault.cpp` — Win32 paths/credential manager guarded by `_WIN32`; CppTerm data
  directory with one-time migration from the pre-rename `RustyTerm` directory; POSIX
  credential-file fallback.
- `src/app/live.cpp` — portable local paths, `/` + `\` home parsing, platform clipboard/theme/paths;
  export envelope format kept Rust-compatible (user-facing extension `.cppterm`); updater
  worker/UI orchestration (Windows x64 self-update; other platforms show the manual GitHub
  download path).
- `CMakeLists.txt` — Qt 6.2+ target `cppterm` for Windows (MSYS2/MinGW), Linux and macOS, plus
  `core_test`, `live_flow_qt_test` and `qt_ui_test` targets.

**Cross-platform status:** Windows x64 is compiled and exercised locally. Linux x64 and macOS
builds are compiled and smoke-checked by the GitHub Actions release workflow (Linux: core tests
plus offscreen snapshot of the packaged tarball; macOS: core tests, `macdeployqt`, ad-hoc
codesign and bundle archive); their full GUI behaviour has not been manually exercised on this
machine. Native Keychain / Secret Service integration is not wired (POSIX uses the `0600` file
fallback). The single-file `.exe` wrapper is Windows-only packaging; Linux/macOS use the native
CMake build output (Linux raw binary + portable tar.gz, macOS `.app` zip).

## Demo scenes and snapshots

`--scene <name> --snap <png>` renders a deterministic 1280x800@2x PNG with no window and no
vault access. All 33 images are checked in under `snapshots/` (rendered by CppTerm's Qt
backend). Regenerate them with:

```powershell
.\build-qt\cppterm.exe --scene <name> --snap snapshots\<name>.png --size 1280x800 --scale 2
```

Layout, colours, icons and copy mirror the original RustyTerm UI with CppTerm branding (brand,
demo service names, file names, paths).

## Formatting and conventions

- Source layout: `src/models` (domain entities/DTOs + demo terminal model), `src/persistence`
  (SQLite/SQL + vault encryption repository), `src/core` (SSH/SFTP, VT, JSON, updater, socket
  compatibility), `src/app` (application state/use cases), `src/ui` (immediate-mode widgets and
  screens) and `src/platform` (shared interfaces/tokens + Qt 6 adapters under
  `src/platform/qt/`). See `docs/ARCHITECTURE.md` for the layer map. The Win32/GDI+ front-end
  was removed; only Windows-specific blocks inside the cross-platform Qt/backend sources remain.
- **clang-format** (`.clang-format`): LLVM base, 4-space indentation, 120-column limit,
  attached braces, left-aligned pointers, indented case labels, no single-line `if` statements.
  Run `.\scripts\format.ps1` to format and `.\scripts\format.ps1 -Check` to verify (uses
  `clang-format`, e.g. `python -m pip install clang-format`).
- `.editorconfig` enforces UTF-8, LF, final newline and 4-space indentation for C++ (2 spaces for
  Markdown/CMake/JSON).
- Includes use paths relative to `src/` (`models/...`, `persistence/...`, `app/...`, `core/...`,
  `ui/...`, `platform/...`); the only include directory is `src/` (including Qt GUI tests).
- Prefer existing library facilities over private reimplementations: JSON through Qt
  `QJsonDocument`/`QJsonObject` (`core/json.h` is only a UTF-8/`QJsonValue` convenience layer),
  base64/hex through `QByteArray`, UUIDs through `QUuid`, key codes through `Qt::Key`.
  `core/net_compat.h` stays as the minimal WinSock/POSIX socket shim required by libssh2's raw
  socket API.

## Tests

```powershell
# Build all targets (app + core_test + live_flow_qt_test + qt_ui_test)
.\scripts\build-qt.ps1

# Core/backend (283) + key import parser (131), Qt GUI raster (167), Qt GL (14) and live flow (172)
.\scripts\test_qt.ps1

# If the Rust project has no target\debug\examples\dev_server.exe built, pass one explicitly:
.\scripts\test_qt.ps1 -DevServer C:\path\to\dev_server.exe
```

- `tests/core_test.cpp` (283 checks, ALL PASSED): vault create/unlock/wrong password/AAD
  tamper, master-password change, remembered-device unlock + remember/forget toggle, settings
  roundtrip, multi-identity `saveHost` sealing/validation, v1→v2 schema migration (duplicate-host
  merge, sealed blob preservation, forward remap), Qt JSON/base64 helpers, auto-updater (versions,
  release selection, Ed25519/SHA-256 verification, state/throttle, staging,
  apply/rollback/confirm, retry seams), VT emulation and OpenSSH Ed25519 key generation
  (`ssh-keygen` independently validated the generated key format).
- `tests/key_import_test.cpp` (131 checks, ALL PASSED): OpenSSH private-key parsing
  (unencrypted/encrypted/CRLF/key types), public-only and legacy PEM rejection, sibling `.pub`
  comment matching, and `~/.ssh` scan filtering/sorting/already-imported flags.
- `tests/live_flow_test.cpp` (172 checks, ALL PASSED): drives the real `App`/`Ui` paint and
  dispatch paths headlessly against the Rust synthetic `dev_server` (127.0.0.1:2222, `dev` /
  `devpass`, throwaway vault, master password `change-me-12345`): onboarding creates a vault;
  host editor adds a host and a second user identity; keychain generates and imports Ed25519
  keys; same-user tab reuse vs new-user tab; quick connect adds identity to existing host;
  snippet/settings persist; TOFU dialog -> live PTY echo; resize; real async SFTP
  upload/download/external drop/cancel; local forwarding listener; encrypted export with
  identities; lock/unlock and workspace restore/reconnect.
- `tests/qt_ui_test.cpp` (raster 167/167, `--gl` 14/14): real Qt window driven with Qt events -
  hover repaint, Files button click, wheel scrolling, I-beam cursor over a text field, Ctrl+K
  palette, overlay/toast entrance animations affecting rendered pixels, typing, Backspace,
  Ctrl+V clipboard, IME commit, Escape/Enter behaviour, resizable sidebar/dock, SFTP drag &
  drop (in-app + OS files), maximize/split layouts, multi-identity host editor/sidebar, key
  import form controls, `QWidget::grab`, and `QOpenGLWidget` framebuffer capture/input/animation.
- `tests/ssh_probe.cpp`: standalone libssh2/socket probe.
- `scripts/test_qt.ps1` runs `core_test.exe`, both GUI tests and (when `dev_server.exe` is
  available) the live flow test; `scripts/bench_qt.ps1` reproduces the measurements below
  (writes `build-qt/bench-qt.json`).

## Performance and space snapshot

Measured on this machine, 2026-12-28 (representative quiet run; `bench_qt.ps1` rewrites
`build-qt\bench-qt.json` and values vary with machine load), release artifacts; full method
and conversation in `BENCHMARKS.md`). Build-time comparison (clean/incremental) is in
`BENCHMARKS.md`; a historical three-way comparison including the Blood implementation (before the
Windows-only legacy build was removed) is in `docs/COMPARISON-BLOOD.md`. Rust baseline:
`C:\Users\edom_\RustProjects\rustyterm` v0.2.1 (CPU-first Rune UI).

### Space

| Artifact | C++ CppTerm (Qt 6) | Rust v0.2.1 |
|---|---:|---:|
| Desktop executable | **2.60 MiB** (2,721,310 B) | 22.44 MiB (23,526,912 B) |
| Single-file bundle (`dist\CppTerm-0.2.1-x64.exe`, LZMA2 + x86 BCJ + launcher) | **24.30 MiB** (25,481,484 B, 1 file) | 22.44 MiB (single exe) |
| Runtime payload (exe + required DLLs + assets) | 87.58 MiB (91,832,476 B, 53 files incl. `.qt` metadata; 51 distribution files) | 22.44 MiB (single exe) |
| App source files (`src` + `qt`) | 46 files | 105 files |
| Source lines (non-empty; total in parentheses) | 23,153 (24,584) | 67,236 (71,557) |
| Source bytes | 949,333 B (0.91 MiB) | 2,559,835 B (2.44 MiB) |

The Qt payload is dominated by ICU (`libicudt79.dll` ~32 MiB), the Qt DLLs (~25 MiB), OpenSSL
(~5.4 MiB) and the MinGW/GLib/HarfBuzz dependencies plus the 1.39 MiB `assets/` folder. Unused
image-format/icon-engine/touch/network-info/TLS plugins and `Qt6Network.dll` are not deployed.
The single-file bundle compresses the 51 runtime files (87.57 MiB raw) with LZMA2 + x86 BCJ to
23.69 MiB and adds a 0.61 MiB launcher stub (**24.30 MiB total**). Qt's executable is 88.4 %
smaller than Rust's, but its runtime payload is 3.9x Rust's single-file exe; the single-file
bundle is 1.08x the Rust single exe. Source is 34.4 % of Rust's non-empty line count (37.1 % of
bytes) after clang-format.

### GUI process footprint (idle after 1.8 s settle)

Latest run (`build-qt\bench-qt.json`): Windows clamped the initial 1280x800 request to a
1022x634 logical window at 125 % scaling, so Qt working-set values are ~2–3 MiB lower than at
1280x800 (see `docs\COMPARISON-BLOOD.md` for 1280x800 figures). Rust column: documented 1280x800
values.

| Metric | Qt GL (opt-in) | Qt raster (default) | Rust v0.2.1 |
|---|---:|---:|---:|
| Demo workspace — working set | 158.6 MiB | **47.1 MiB** | 43.0 MiB |
| Demo workspace — private bytes | 226.4 MiB | 48.0 MiB | 17.3 MiB |
| Demo workspace — peak working set | 163.5 MiB | 47.1 MiB | 43.0 MiB |
| Live onboarding — working set | 150.2 MiB | **49.4 MiB** | 41.7 MiB |
| Live onboarding — private bytes | 214.5 MiB | 50.0 MiB | 16.2 MiB |
| Live onboarding — peak working set | 153.8 MiB | 49.4 MiB | 41.7 MiB |
| Handles / threads (live) | 458 / 14 | 344 / 10 | 266 / 27 |
| Startup to window — demo | 536 ms | 183 ms | 28.2 ms |
| Startup to window — live | 564 ms | 225 ms | 55.0 ms |
| Idle CPU over 4 s — live | 0.063 s | 0.031 s | 0.000 s |

GPU mode loads `opengl32.dll` + the AMD OpenGL driver (`atio6axx.dll`) and costs ~110 MiB extra
working set; raster mode loads no OpenGL ICD.

### Rendering and fluidity

| Measurement | Result |
|---|---|
| Headless paint, all 33 scenes, 1280x800 logical (software `QImage`) | **median 6.76 ms**, min 2.17, max 9.97 |
| Headless paint, all 33 scenes, 2560x1600 @2x | median 19.51 ms, min 9.87, max 24.06 |
| On-screen paint per frame, palette open, 1022x634 logical window at 125 % | **GL 3.98 ms/frame** (`paintGL`) vs **raster 7.35 ms/frame** (`paintEvent`) |
| Overlay entrance | 170 ms `OutCubic` fade (dialog + scrim together), verified pixel-changing mid-flight |
| Toast entrance | 200 ms `OutCubic` fade + 12 px slide, verified pixel-changing mid-flight |
| Polling | 16 ms `Qt::PreciseTimer`; repaint only when `App::tick()` reports a change |
| Headless snapshot, 1280x800@2x, all 33 scenes (process start + render + PNG) | median 268 ms latest run (min 224, max 286; 358 ms in an earlier run; load variance) |
| Automated checks | core/backend 283 + key-import 131, Qt live flow 172/0, Qt GUI raster 167/167, GL 14/14, 33/33 snapshots |

Build times: C++ Qt clean 82.9 s (re-run 2026-12-28 after the QtCore migration: 70.8 s) / incremental 10.7 s; Rust release clean 527.2 s (8m47s) /
incremental 227.6–256.4 s; Blood release cold 38.6 s / incremental 7.5–7.9 s (see
`BENCHMARKS.md`).

## Security

- Unlock with Argon2id (64 MiB / 3 / 1, v1.3) -> KEK unwraps a random 256-bit DEK; all secret
  columns use XChaCha20-Poly1305 with a fresh 24-byte nonce and field-specific AAD
  `vault_id|table|record_id|field`.
- Master password, host passwords, private keys and passphrases are never logged or printed;
  plaintext buffers are wiped with `sodium_memzero` on lock/failure paths.
- Host-key verification cannot be bypassed: unknown keys stop at the TOFU dialog, mismatches
  fail the pane with an explanation and no override.
- SSH algorithm policy is restricted to modern KEX (curve25519/ECDH/DH>=2048 SHA-2), AEAD/CTR
  ciphers, SHA-2 MACs and Ed25519/ECDSA/RSA-SHA2 host keys.
- OSC 52 clipboard writes and OSC 8 hyperlinks from remote output are ignored.
- Device unlock: Windows Credential Manager on Windows (target `RustyTerm:vault:<id>` kept for
  compatibility with vaults created by the original Rust app); POSIX builds store the wrapped key
  in a `0600` file under a `0700` directory inside the user's data directory. A remembered device
  auto-unlocks at startup and survives manual/auto lock; Settings -> Security toggles Remember this
  device, and Auto-lock offers 10 min, 30 min or Always (never auto-lock while idle).
- Migration copies the encrypted vault and workspace files from the pre-rename `RustyTerm` data
  directory once, without overwriting anything already in `CppTerm`.
- Auto-updates: HTTPS-only GitHub Releases via the hardened system `curl` transport, Ed25519
  signature over `SHA256SUMS.txt` (embedded public key, fixed order, no override), constant-time
  SHA-256 payload check, 24 h throttle, staging next to the executable, rollback after two
  unconfirmed launches, and no automatic restart without the user. See `docs/UPDATER.md`.
- This rewrite is a local comparison project and has not received a security audit; do not use
  it for production secrets yet.

## Layout

```
.github/workflows/       release.yml: tag-driven Windows/Linux/macOS builds, tests, packaging, Ed25519 signing, GitHub Release
CMakeLists.txt           cross-platform Qt 6 target `cppterm`, core_test, live_flow_qt_test, qt_ui_test
src/models/              entity headers (host.h, group.h, ssh_key.h, known_host.h, snippet.h,
                         port_forward.h, file_entry.h), demo_data.h + demo_seed.cpp, model.cpp
                         helpers, demo_terminal.h/.cpp, umbrella model.h; no SQL or UI
src/persistence/         vault.h/.cpp (lifecycle/schema/sealing), vault_read.cpp (loadAll),
                         vault_hosts.cpp (groups/hosts), vault_keys.cpp (SSH keys/known hosts),
                         vault_content.cpp (snippets/forwards/settings), vault_workspace.cpp
                         (AppPaths/workspace files), vault_sql.h/.cpp (private Stmt+helpers),
                         vault_crypto.h/.cpp (Argon2id/XChaCha20/Ed25519/fingerprints),
                         credential_store.h/.cpp (credential store), win_utf8.h
src/core/                engines: ssh.* (libssh2 transport, PTY shell I/O thread, SFTP, LocalForwarder),
                         vt.* (VT emulator), json.* (UTF-8 helpers over Qt QJsonDocument/QByteArray),
                         updater.* (GitHub Releases check, Ed25519/SHA-256 verification,
                         stage/apply/rollback, state), net_compat.h (WinSock/POSIX sockets)
src/app/                 application layer: app.h/.cpp (state, scenes, dispatch), actions.cpp,
                         live.h/.cpp (real vault/SSH/SFTP wiring), state.h
src/ui/                  immediate-mode UI: ui.h/.cpp, icons.h/.cpp, and every screen/overlay
                         (auth, shell, terminal_view, sftp, palette, settings, keys, snippets,
                         forwarding, host_editor, hostkey, ie, split_menu)
src/platform/            shared contracts/tokens: theme.h, gfx.h, platform.h
  qt/                    Qt 6 adapters: main_qt.cpp (window/CLI), app_qt.h (Canvas/Controller),
                         gfx_qt.cpp (QPainter Gfx backend), platform_qt.cpp (clipboard/paths/dialogs/DWM)
assets/                  bundled OFL fonts, branding, licenses (from the Rust project)
snapshots/               all 33 CppTerm scene renders (Qt backend, 1280x800@2x)
docs/                    ARCHITECTURE.md, PARITY.md, UPDATER.md, COMPARISON-BLOOD.md
tests/                   core_test.cpp, key_import_test.cpp, live_flow_test.cpp, qt_ui_test.cpp, ssh_probe.cpp
tools/                   sfx_stub.cpp/.rc + sfx_pack.cpp (LZMA single-file launcher + packer)
scripts/                 build-qt, test_qt, bench_qt, pack_single_exe, package-linux.sh, package-macos.sh, sign-release.mjs, format
dist/                    CppTerm-0.2.5-x64.exe (single-file Windows distribution)
```

## License

The rewrite keeps the upstream project's dual license: MIT OR Apache-2.0 (`LICENSE-MIT`,
`LICENSE-APACHE`). Bundled fonts are SIL OFL 1.1; vendored libraries retain their own licenses
(ISC, Public Domain, BSD-3-Clause, Apache-2.0, Zlib).
