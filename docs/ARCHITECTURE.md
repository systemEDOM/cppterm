# Architecture

CppTerm is a Qt 6 desktop application with explicit, folder-based layers. There is no DI
container or ORM: dependencies are passed manually and SQL lives in `src/persistence`.

## Source layout

```text
src/
  models/     Domain data shapes, one header per entity (`host.h` with `Host` server +
              `HostIdentity` per user, `group.h`, `ssh_key.h`, `known_host.h`, `snippet.h`,
              `port_forward.h`, `file_entry.h`), `demo_data.h` + `demo_seed.cpp` for demo
              fixtures, `demo_terminal.*` for terminal/session state, and `model.h` as an
              umbrella include. No SQL, no Qt UI.
  persistence/ Persistence (plain SQL, no ORM):
              `vault.{h,cpp}` (lifecycle, schema v2, v1→v2 host/identity migration,
              password/lock/keychain, sealing),
              `vault_read.cpp` (`loadAll`), `vault_hosts.cpp` (groups/hosts/identities),
              `vault_keys.cpp` (SSH keys/known hosts), `vault_content.cpp`
              (snippets/forwards/settings), `vault_workspace.cpp` (AppPaths/workspace files),
              `vault_sql.{h,cpp}` (private `Stmt` RAII + shared helpers),
              `vault_crypto.{h,cpp}`, `credential_store.{h,cpp}`, `win_utf8.h`.
  core/       UI-agnostic engines and helpers: SSH/SFTP (libssh2), VT emulator, signed updater,
              OpenSSH key import / `.ssh` scan (`key_import.*`), JSON helpers, shared ASCII/text
              helpers, WinSock/POSIX socket shim.
  app/        Application layer: `App` state/controller, UI actions, live vault/SSH/SFTP wiring,
              workspace/settings state. Depends on models, persistence, core and platform contracts.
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
| Entities / DTOs | `src/models/{host,group,ssh_key,known_host,snippet,port_forward,file_entry}.h` | Plain structs; `model.h` is an umbrella include for compatibility. No annotations, no SQL. |
| Demo/session models | `src/models/demo_data.h`, `demo_seed.cpp`, `demo_terminal.h` | `DemoData` + `DemoData::seed()` fixtures separated; `SessionProfile`, `Tab`, `Run` terminal state. |
| Persistence facade | `src/persistence/vault.{h,cpp}` | `Vault` owns plain SQLite SQL/CRUD (`loadAll`, `saveHost`, ...), split by aggregate across `vault_{read,hosts,keys,content}.cpp`; sealed-field lifecycle stays in `vault.cpp`. Crypto lives in `vault_crypto.*`; OS credentials in `credential_store.*`. |
| Services / use cases | `src/app/app.*`, `live.*`, `actions.cpp`, `state.h` | Application state machine, vault/SSH/SFTP orchestration, settings, updates. |
| Technical services | `src/core/*` | `ssh.*` transport/SFTP/forwarding, `vt.*` terminal emulator, `updater.*` release/update state machine, `json.*` Qt JSON helpers, `net_compat.h` socket shim. |
| Views / controllers | `src/ui/*` | Immediate-mode rendering and input handling; files are grouped by screen/overlay. |
| Framework adapters | `src/platform/qt/*` | Only place that directly owns Qt window/rendering/platform details. |
| Shared contracts | `src/platform/{gfx,platform,theme}.h` | Interfaces/tokens used by UI and app code. |
| Composition root | `src/platform/qt/main_qt.cpp` | Builds `App`/`Ui`/`Gfx`, parses CLI, starts the Qt event loop. |

## Dependency direction

```text
models  <-  persistence  <-  app  <-  ui
                ^          ^        ^
                |          |        |
              core --------+        platform (contracts)
                                    platform/qt (Qt adapters)
```

`models` is the leaf (plain data types). `persistence` uses models + core JSON/SQLite. `core` is
UI-agnostic. `ui` calls into `app` and draws via `platform/gfx.h`; only `platform/qt` implements
Qt-specific behavior. `platform/qt/main_qt.cpp` wires everything together.

## Where to add code

- New entity/field: add/extend the matching header in `src/models/` (+ mapping in `src/persistence/vault.cpp` if persisted); `model.h` only needs updating for a new entity header.
- Demo fixture data: `src/models/demo_seed.cpp`; shared model helpers: `src/models/model.cpp`.
- New SQL/table/migration or encrypted field: `src/persistence/vault.cpp` (schema/lifecycle) plus the matching `vault_{read,hosts,keys,content}.cpp`; shared SQL helpers live in `vault_sql.{h,cpp}`.
- New crypto primitive: `src/persistence/vault_crypto.{h,cpp}`; OS credential storage: `src/persistence/credential_store.{h,cpp}`.
- New SSH/SFTP/VT/updater behavior: `src/core/*`.
- New use case/action/state transition: `src/app/*`.
- New screen/widget/overlay: `src/ui/*` (add the `.cpp` and let the `src/ui/*.cpp` CMake glob pick it up).
- New Qt platform/rendering hook: `src/platform/*.h` + `src/platform/qt/*.cpp`.
- Shared string helpers live in `src/core/text_util.*`; shared screen/dialog helpers live in
  `src/ui/screen_helpers.*`.
- Update `CMakeLists.txt` only when adding a new file outside `src/ui/` (explicit source list) or a new include root.

Includes are written relative to `src/` (for example `#include "models/model.h"`,
`#include "persistence/vault.h"`, `#include "platform/gfx.h"`). The only include root is `src/`.
