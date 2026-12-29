# AGENTS.md

## Proyecto

CppTerm es una aplicación de terminal/escritorio en **C++20 + Qt 6 Widgets** para Windows, Linux y macOS. Usa CMake + Ninja; `CMakeLists.txt` es compartido por las tres plataformas. Documentación: `README.md`, `BENCHMARKS.md` y `docs/` (`ARCHITECTURE.md`, `UPDATER.md`, `PARITY.md`, `COMPARISON-BLOOD.md`).

## Build y tests

### Linux (Ubuntu, probado en CI)

Paquetes apt:

```bash
build-essential cmake ninja-build pkg-config qt6-base-dev qt6-qpa-plugins libsodium-dev libsqlite3-dev libssh2-1-dev libssl-dev zlib1g-dev libgl1-mesa-dev
```

Configurar, compilar y ejecutar el test headless:

```bash
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-linux/core_test
```

### Windows (MSYS2 UCRT64)

```powershell
.\scripts\build-qt.ps1
```

El script localiza MSYS2 (o usa `$env:MSYS2_BASH`) y compila en `build-qt\` con Qt 6 / GCC UCRT64, CMake y Ninja (`-Reconfigure` para reconfigurar, `-Debug` para Debug). Test: `.\build-qt\core_test.exe`.

### macOS (Homebrew Qt 6)

```bash
brew install cmake ninja pkg-config qt libsodium sqlite libssh2 openssl@3
export PKG_CONFIG_PATH="$(brew --prefix libsodium)/lib/pkgconfig:$(brew --prefix sqlite)/lib/pkgconfig:$(brew --prefix libssh2)/lib/pkgconfig:$(brew --prefix openssl@3)/lib/pkgconfig"
cmake -S . -B build-macos -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix openssl@3)" \
  -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
cmake --build build-macos -j"$(sysctl -n hw.ncpu)"
./build-macos/core_test
```

### Tests

`core_test` es la suite headless (solo QtCore, sin GUI; en Linux requiere `QT_QPA_PLATFORM=offscreen`). También se construyen `qt_ui_test` y `live_flow_qt_test`, pero la CI solo ejecuta `core_test`.

## CI

- `.github/workflows/ci.yml`: se ejecuta en pull requests, push a `main` y `workflow_dispatch`. Compila en Linux (`ubuntu-latest`) y Windows (`windows-latest`, MSYS2 UCRT64) y ejecuta `core_test`. Es la señal de feedback para PRs.
- `.github/workflows/release.yml`: se ejecuta solo en tags `v*` (construye/empaqueta Windows, Linux y macOS, firma `SHA256SUMS.txt` y publica GitHub Release) o en `workflow_dispatch` (solo artefactos, sin publicar).

## Reglas de release

- No crear ni pushear tags `v*` ni publicar releases sin pedido explícito del usuario.
- El tag debe coincidir con `project(cppterm VERSION X.Y.Z ...)` de `CMakeLists.txt` (actualmente `0.2.3`) y apuntar a un commit en `main`.
- No tocar la lógica de firma/publicación de `release.yml` (`UPDATE_SIGNING_KEY`, `scripts/sign-release.mjs`, job `publish`) sin aprobación explícita.

## Reglas git

- Trabajar en una rama y abrir PR; esperar a que pase CI antes de integrar.
- No hacer push directo a `main` salvo que el usuario lo pida explícitamente.
