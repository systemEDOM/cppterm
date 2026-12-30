# Feature parity matrix - CppTerm (C++) vs RustyTerm v0.2.1

Status legend: **Yes** = implemented and exercised in the C++ app; **Partial** = useful subset
works, with the noted gap; **No** = not wired in live mode (the synthetic demo scene may still
render).

## Front-end and platform integration

CppTerm's presentation layer is built on **Qt 6 Widgets** while keeping the shared immediate-mode
UI (`src/ui`), application layer (`src/app`), models (`src/models`), persistence (`src/persistence`) and core engine (`src/core`), with Qt adapters in `src/platform/qt/`. The `Gfx` interface has a single Qt `QPainter` implementation (`src/platform/qt/gfx_qt.cpp`); the earlier GDI+ backend was removed.

| Capability | Status | Notes |
|---|---|---|
| Qt 6 Widgets front-end (`src/platform/qt/main_qt.cpp`, `src/platform/qt/app_qt.h`) | **Yes** | Native Qt window, `QApplication` event loop, high-DPI scaling (`PassThrough`), window icon. |
| Rendering canvases | **Yes** | Default: raster `QWidget` canvas (works on every desktop/session, lowest RAM, fastest startup). GPU: `QOpenGLWidget` + `QPainter` via `--render gl` or `CPPTERM_RENDER=gl` (tested; loads the platform OpenGL driver). After `show()` the canvas is kicked to repaint at 0/80/250 ms, and a 900 ms watchdog falls back to raster unless `QOpenGLWidget::frameSwapped` reported a presented frame. Startup/canvas/Qt-warning diagnostics are written to `%TEMP%\cppterm-ui.log`. |
| Smooth animations | **Yes** | Scope overlays + dialogs fade in (170 ms `OutCubic` alpha via `Gfx::pushLayer`), toasts fade and slide in (200 ms, 12 px). Driven by `QVariantAnimation`; skipped in snapshot/headless mode. |
| Hover / scrolling | **Yes** | Hover updates on mouse-move without waiting for the live poll; wheel scrolling uses `Ui::onWheel`. |
| Native clipboard | **Yes** | `Qt::clipboard` through `platform_qt.cpp`; Ctrl+V paste and copy shortcuts feed the shared input layer. |
| IME / text input | **Yes** | `Qt::WA_InputMethodEnabled` + `QInputMethodEvent::commitString` into the focused field or terminal; tested with a synthetic commit. AltGr safe (Ctrl+Alt printable text is typed, not treated as a shortcut). |
| Native file dialogs | **Yes** | Export uses `QFileDialog::getSaveFileName`, key import uses `getOpenFileName` in GUI builds; headless tests keep deterministic paths. External export import file picker remains demo-only (import wizard is not wired live). |
| Native light/dark theme | **Yes** | `System` theme reads `QStyleHints::colorScheme()` and follows `colorSchemeChanged` live. |
| Native title bar color | **Yes (Windows 11)** | Caption bar painted brand navy `#003473` with light text/glyphs through DWM (`DWMWA_CAPTION_COLOR`, `DWMWA_TEXT_COLOR`, border, immersive dark mode), re-applied if Qt recreates the HWND; older Windows keeps its default caption. |
| Open URLs / paths | **Yes** | `QDesktopServices::openUrl`; documents/home via `QStandardPaths`. |
| Cross-platform sources | **Yes (CI builds for Linux/macOS)** | Windows/Linux/macOS: POSIX sockets (`src/core/net_compat.h`), `Qt::Key` key codes passed directly to `App::onKey`, POSIX paths + `$XDG_DATA_HOME`/`~/Library/Application Support`, POSIX credential-file fallback, CMake config. Windows is compiled and exercised locally; Linux x64 and macOS are built and smoke-checked by the release workflow (full GUI behaviour not manually exercised locally). |

## UI and scenes

| Capability | Status | Notes |
|---|---|---|
| 33 deterministic demo scenes (`--scene`) | **Yes** | All render to 2560×1600 PNGs without a window; see `snapshots/`. |
| Onboarding / locked / error states | **Yes** | Live onboarding creates the vault; demo locked accepts `demo`, live locked accepts the real master password. |
| Navy & Azure theme, dark / light / System | **Yes** | Same tokens, fonts, radii, icons and copy. System follows the OS via Qt (`QStyleHints::colorScheme`). |
| Workspace shell: sidebar, filters, tabs, flat split, status bar, empty states, toasts | **Yes** | Tab rename/context menus, close confirmation for connected tabs, launcher tab and drag-to-reorder are not implemented. |
| Files dock + full-window SFTP view | **Yes** | All screens and hit regions implemented; live data via real SFTP. |
| Host editor (one server, multiple users/identities; auth modes, key picker, tags, notes, favorite) | **Yes** | One host per normalized `hostname:port`, with a user list (username + password/key/agent, default marker). Live save/delete persist to the vault; password placeholders never show saved secrets. |
| Multi-user hosts / session reuse | **Yes** | Sidebar expands a multi-user host to its identities (`host-identity:<hostId>:<identityId>`); tabs render `label · username`. Opening the same host+user reuses the existing tab; another user opens a new tab. Workspace stores the identity id; SFTP and forwarding follow the selected identity. |
| Host-key verification modals (TOFU + mismatch) | **Yes** | Live TOFU dialog; live mismatch fails the pane and offers Known hosts, where deleting the old entry makes the next connect prompt again. |
| Keychain, Known hosts, Snippets, Port forwarding, Import/Export, Settings, Palette, Split menu | **Yes** | Every overlay is interactive; live gaps are listed below. |
| Keyboard shortcuts (Ctrl+K, palette nav, Ctrl+Shift+N/L/S, Ctrl+B, Ctrl+comma, Ctrl+Tab, terminal chords) | **Partial** | Core shortcuts and terminal key encoding work via Qt key events (`Qt::Key` values passed directly); snippets have no global Run shortcut; F2 inline rename and context-menu keys are not implemented. Qt GUI smoke test covers Ctrl+K, typing, Backspace, Ctrl+V and Escape. |

## Vault, data and security

| Capability | Status | Notes |
|---|---|---|
| SQLite schema v2 (`hosts` + `host_identities`), WAL/FK/secure_delete, v1 auto-migration | **Yes** | `%LOCALAPPDATA%\CppTerm\vault.db` on Windows (or `CPPTERM_DATA_DIR`). POSIX defaults: `$XDG_DATA_HOME/CppTerm` or `~/.local/share/CppTerm` (Linux), `~/Library/Application Support/CppTerm` (macOS). Existing v1 vaults open and migrate automatically: duplicate `hostname:port` rows merge into one host with an identity per user, legacy host password blobs stay decryptable (same AAD), and port forwards are remapped. On first launch, if CppTerm has no vault yet and the pre-rename `RustyTerm` directory has one, `vault.db` (+ WAL/SHM), `workspace.json` and `updater-state.json` are copied once into `CppTerm`. `user_version` guard rejects newer schemas. |
| Argon2id + XChaCha20-Poly1305, sealed-blob format, AAD binding | **Yes** | Same parameters and AAD; wrong password / tampered AAD fails cleanly (unit tested). |
| OS credential-store unlock | **Yes / Partial** | Windows: Windows Credential Manager (target `RustyTerm:vault:<id>`, kept for compatibility with vaults created by the original Rust app); Linux/macOS: wrapped key in a per-user `0600` file under the data directory (native Keychain/Secret Service integration is not wired). Enabled on onboarding or Settings -> Security (Remember this device); auto-unlocks at startup, survives manual/auto lock, and Settings can forget the device. |
| Master password change | **Partial** | `Vault::changeMasterPassword` implemented and tested; not yet exposed in the live Settings overlay. |
| Auto-lock timer | **Yes** | Live mode locks after 10 or 30 minutes of inactivity; `Always` disables idle auto-lock until manual lock/quit. Demo stores the preference only. |
| Settings persistence (`app.settings.v1`) | **Yes** | Theme, font size, scrollback, auto-lock (10/30/Always) and booleans round-trip through the vault. Live Settings draws Appearance, Terminal, Security (including Remember this device), Updates and About; master-password change is not exposed there yet. |
| Workspace restore (`workspace.json`) | **Yes** | Tabs restore disconnected, including their host + identity (`identity_id`, with migrated-id/default fallbacks and one tab per host+user); active/secondary/split indices preserved; never auto-connects. |
| Export v1 (encrypted + plaintext) | **Yes** | Real envelope; Qt GUI uses the native save dialog (default `Documents\CppTerm\<name>.cppterm`), headless tests write `Documents\CppTerm\<name>.cppterm`; new exports use the `.cppterm` extension while the `rustyterm-export` envelope format id and AAD are kept unchanged for interoperability with existing/RustyTerm exports. Host objects carry default-identity compatibility fields plus an `identities` array (username/auth/key fingerprint/password per user); verified by decrypting in the E2E test. |
| Import wizard (preview / conflicts / apply) | **Partial** | Full interactive demo wizard; in live mode the wizard is shown but external-file import is not wired (the confirm path reports this instead of applying demo records). |
| OpenSSH config import | **No** | Not ported. |
| Ed25519 key generation | **Yes** | Valid OpenSSH `openssh-key-v1` armor verified by `ssh-keygen -y` / `-lf`; stored sealed in the vault. |
| OpenSSH key import / passphrase-protected generation | **Yes / Partial** | Live keychain imports OpenSSH private-key files via the native file picker or scans `~/.ssh` (skips non-keys/`.pub`), derives key type/SHA256 fingerprint/public key and uses a matching sibling `.pub` comment; encrypted keys require a passphrase stored sealed in the vault. Duplicate fingerprint/name rejected; imported armor is verified decryptable in the E2E test. Passphrase-protected *generation* and legacy PEM/agent E2E remain unsupported. |

## SSH, terminal, SFTP, forwarding

| Capability | Status | Notes |
|---|---|---|
| SSH password / private-key / agent auth | **Yes / Partial** | Password tested end to end (plus key generation format verified); private-key and agent code paths exist in `ssh.cpp`; agent auth not automated-tested. |
| Per-hop host-key verification, TOFU, mismatch block | **Yes** | Verified against `dev_server`; fingerprint and public key persisted on trust. |
| Jump-host chains | **No** | `jump_chains` storage and multi-hop connect are not wired. |
| Modern algorithm policy | **Yes** | Modern KEX, AEAD/CTR ciphers, SHA-2 MACs, Ed25519/ECDSA/RSA-SHA2 host keys only. |
| PTY shell, resize, input ordering, reconnect | **Yes** | Dedicated I/O thread per pane; verified echo, resize and reconnect. |
| VT emulator (UTF-8, wide chars, colors, alt screen, scrollback, cursor modes) | **Yes** | Unit tested with SGR, 256/truecolor, alt screen, scrollback, wide chars; OSC 52 ignored, title captured. |
| Terminal mouse selection, multi-line paste confirm, remote tab titles | **No** | Ctrl+C / Ctrl+Shift+C copies the visible buffer; Ctrl+V / Ctrl+Shift+V pastes bracketed-aware. |
| Snippet paste / run over SSH | **Yes** | Uses bracketed paste + Enter with optional confirm bar. |
| SFTP browse / mkdir / rename / delete / upload / download | **Yes** | Upload/download write `<name>.part` then rename; verified against `dev_server`. |
| SFTP async transfers, progress, cancel, OS file drop | **Yes** | Transfers run in worker sessions (own SSH connection) with throttled progress updates and cancel + `.part` cleanup; in-app row drag & drop and Explorer/Finder external drops upload to Remote; verified against `dev_server` (non-blocking queue time, Done, cancel). Overwrite prompt is still not implemented. |
| Local port forwarding (`-L`) | **Yes** | Real TCP listener + direct-tcpip channel per client; start/stop synced with running rules. |
| Dynamic SOCKS5 (`-D`) and remote (`-R`) forwarding | **No** | Stored/edited as vault metadata; starting them yields an explanatory toast. Auto-start on connect is not applied. |

## Release/updater

| Capability | Status | Notes |
|---|---|---|
| GitHub Releases check, Ed25519 manifest verification, staging, restart strip/apply, rollback | **Yes** | Windows x64 self-update: 24 h throttled check after unlock (opt-out), Ed25519 signature over `SHA256SUMS.txt` verified before download, SHA-256 payload check, state in `updater-state.json`, Settings -> Updates, update strip with `Release notes`/`Later`/`Restart now` (session confirmation), next-launch apply, unconfirmed rollback and failed-version loop guard. Other platforms show the manual GitHub download path. Details in `docs/UPDATER.md`. |
| Installer / packaging scripts / CI | **Yes** | Tag-triggered GitHub Actions release (`.github/workflows/release.yml`) builds/tests/packages Windows x64 (raw updater payload + single-file LZMA2 `.exe`), Linux x64 (raw binary + portable `.tar.gz` with bundled non-system libs/Qt plugins), and macOS (`CppTerm.app` zip via `macdeployqt`, ad-hoc signed); `SHA256SUMS.txt` covers every asset and is signed to `SHA256SUMS.txt.sig` (`scripts/sign-release.mjs`), published draft-first for `systemEDOM/cppterm`. An Inno Setup installer is not provided. |

## Verification

- `tests/core_test.cpp` (`build-qt\core_test.exe`, CMake target `core_test`) - vault/crypto/
  keychain/VT/JSON/updater/key-generation/multi-identity host + v1→v2 migration unit checks
  (283 checks).
- `tests/key_import_test.cpp` (`build-qt\key_import_test.exe`) - OpenSSH private-key parsing and
  `~/.ssh` scan checks (131 checks).
- `tests/live_flow_test.cpp` (`build-qt\live_flow_qt_test.exe`) - headless E2E against the Rust
  `dev_server` (172 checks), run by `scripts\test_qt.ps1`.
- `tests/qt_ui_test.cpp` - real Qt window smoke test (raster: 167 checks; `--gl`: 14 checks):
  hover repaint, mouse clicks, wheel scroll, I-beam cursor over inputs, Ctrl+K palette,
  overlay/toast entrance animations changing rendered pixels, typing, Backspace, Ctrl+V
  clipboard, IME commit, Escape, Enter to open a host, resize/layout, SFTP drag & drop,
  multi-identity host editor/sidebar, key import form, and `QOpenGLWidget` framebuffer capture.
- `qt_ui_test.exe --bench` / `--gl --bench` — on-screen paint cost for the raster and GL canvases.
- `scripts\bench_qt.ps1` — reproducible footprint, paint, window and snapshot measurements.
- Black-window diagnostics: `%TEMP%\cppterm-ui.log` records renderer, screen/DPR, canvas
  build, GL fallback, 1.5 s status (`renderCount`, `glValid`, `presented`) and Qt warnings for
  every GUI launch.

## Verified end-to-end (`tests/live_flow_test.cpp`)

The E2E harness drives the real `App`/`Ui` paint and dispatch paths headlessly against the Rust
synthetic `dev_server` (127.0.0.1:2222, user `dev` / `devpass`, throwaway vault directory,
master password `change-me-12345`):

1. Onboarding creates a real vault; host editor adds one host (`local-dev`) with a sealed password.
2. Keychain generates an Ed25519 key and imports an existing OpenSSH private-key file (armor
   decrypts from the vault, duplicate fingerprint rejected).
3. Snippet save persists through the live diff sync; Settings theme change persists.
4. Connect → unknown-host-key prompt → Trust and connect → live PTY echo (`echo hello-from-cpp`);
   clicking the same host row reuses the tab, a second user identity opens a new tab, and quick
   connect adds a new identity to the existing host instead of duplicating it.
5. Window resize updates grid rows/columns and sends PTY resize.
6. Files dock opens live SFTP; async upload of `hello.txt`, download with matching content,
   external file drop queues immediately and completes, and cancel keeps the row `Cancelled`.
7. Port-forwarding rule with the local listener actually running.
8. Encrypted export: envelope parses, Argon2id + XChaCha20-Poly1305 decrypt with the export
   password, payload contains the host, default compatibility fields and its `identities` array.
9. Explicit lock clears the DEK (keeping a remembered device); wrong path rejected; unlock restores
   workspace with the tab disconnected; reconnect succeeds against the saved known host without
   another TOFU prompt; idle auto-lock fires after the configured timeout (Always never locks).

Core unit checks (`tests/core_test.cpp`) cover vault create/unlock/wrong password/AAD tamper,
master-password change, remembered-device unlock/remember/forget, settings roundtrip,
multi-identity save/validation/default normalization, v1→v2 migration (duplicate host merge,
sealed blob preservation, forward remap), Qt JSON/base64, auto-updater (release checks,
Ed25519/SHA-256 verification, state, staging/apply/rollback), VT emulation and OpenSSH key
generation. `ssh-keygen` independently validated the generated key. `key_import_test.cpp` covers
OpenSSH private-key parsing and `.ssh` scanning.
