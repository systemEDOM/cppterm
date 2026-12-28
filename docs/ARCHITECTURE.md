# Architecture

CppTerm is a Qt 6 desktop application with explicit, folder-based layers. There is no DI
container or ORM: dependencies are passed manually and SQL lives in `src/storage`.

## Source layout

```text
src/
  models/     Domain data shapes (entities/DTOs) and demo/session state. No SQL, no Qt UI.
  storage/    Persistence: SQLite schema, SQL queries, Argon2id + XChaCha20-Poly1305 sealing,
              keychain integration and repository-style load/save/delete operations (`Vault`).
  core/       UI-agnostic engines and helpers: SSH/SFTP (libssh2), VT emulator, signed updater,
              JSON helpers, WinSock/POSIX socket shim.
  app/        Application layer: `App` state/controller, UI actions, live vault/SSH/SFTP wiring,
              workspace/settings state. Depends on models, storage, core and platform contracts.
  ui/         Presentation: immediate-mode widgets, icons and every screen/overlay. Draws through
              the `Gfx` interface; never talks to SQLite directly.
  platform/   Shared contracts (`Gfx`, `platform`, design tokens) and the Qt adapter in
              `platform/qt/` (`main_qt`, `app_qt`, `gfx_qt`, `platform_qt`).
```

Tests live in `tests/` (`core_test`, `live_flow_qt_test`, `qt_ui_test`); packaging and launcher
tools live in `scripts/` and `tools/`. Assets, snapshots and docs are top-level directories.

## Layer map (Java/Spring mental model)

| Java/Spring concept | CppTerm location | Notes |
|---|---|---|
| Entities / DTOs | `src/models/model.h` | Plain structs: `Host`, `Group`, `SshKey`, `KnownHost`, `Snippet`, `PortForward`; no annotations, no SQL. |
| Demo/session models | `src/models/demo_terminal.h` | `SessionProfile`, `Tab`, `Run`, terminal transcript state. |
| Repository / persistence | `src/storage/vault.{h,cpp}` | One class currently combines repository API (`loadAll`, `saveHost`, `deleteHost`, `saveKey`, ...) with encryption/decryption. |
| Services / use cases | `src/app/app.*`, `live.*`, `actions.cpp`, `state.h` | Application state machine, vault/SSH/SFTP orchestration, settings, updates. |
| Technical services | `src/core/*` | `ssh.*` transport/SFTP/forwarding, `vt.*` terminal emulator, `updater.*` release/update state machine, `json.*` Qt JSON helpers, `net_compat.h` socket shim. |
| Views / controllers | `src/ui/*` | Immediate-mode rendering and input handling; files are grouped by screen/overlay. |
| Framework adapters | `src/platform/qt/*` | Only place that directly owns Qt window/rendering/platform details. |
| Shared contracts | `src/platform/{gfx,platform,theme}.h` | Interfaces/tokens used by UI and app code. |
| Composition root | `src/platform/qt/main_qt.cpp` | Builds `App`/`Ui`/`Gfx`, parses CLI, starts the Qt event loop. |

## Dependency direction

```text
models  <-  storage  <-  app  <-  ui
                ^          ^        ^
                |          |        |
              core --------+        platform (contracts)
                                    platform/qt (Qt adapters)
```

`models` is the leaf (plain data types). `storage` uses models + core JSON/SQLite. `core` is
UI-agnostic. `ui` calls into `app` and draws via `platform/gfx.h`; only `platform/qt` implements
Qt-specific behavior. `platform/qt/main_qt.cpp` wires everything together.

## Where to add code

- New entity/field: `src/models/model.h` (+ mapping in `src/storage/vault.cpp` if persisted).
- New SQL/table/migration or encrypted field: `src/storage/vault.{h,cpp}`.
- New SSH/SFTP/VT/updater behavior: `src/core/*`.
- New use case/action/state transition: `src/app/*`.
- New screen/widget/overlay: `src/ui/*` (add the `.cpp` and let the `src/ui/*.cpp` CMake glob pick it up).
- New Qt platform/rendering hook: `src/platform/*.h` + `src/platform/qt/*.cpp`.
- Shared string helpers live in `src/core/text_util.*`; shared screen/dialog helpers live in
  `src/ui/screen_helpers.*`.
- Update `CMakeLists.txt` only when adding a new file outside `src/ui/` (explicit source list) or a new include root.

Includes are written relative to `src/` (for example `#include "models/model.h"`,
`#include "storage/vault.h"`, `#include "platform/gfx.h"`). The only include root is `src/`.
