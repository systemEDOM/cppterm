# Comparativa RustyTerm: C++ (Qt 6) vs Rust original vs Blood

> **Nota posterior (renombrado):** después de estas mediciones el proyecto C++ se renombró a
> **CppTerm** (`C:\Users\edom_\CLionProjects\cppterm`, ejecutable `cppterm.exe`, bundle
> `dist\CppTerm-0.2.1-x64.exe`, datos en `%LOCALAPPDATA%\CppTerm`). Este informe conserva los
> nombres y rutas `rustyterm`/`RustyTerm` con los que se midieron los binarios antes del
> renombrado; las cifras de C++ no se re-midieron aquí (las post-renombrado están en
> `BENCHMARKS.md`).
> Además, el front-end Win32/GDI+ legacy y su build (`build.ps1`, `third_party`, `build/`) se eliminaron después; el proyecto actual es solo Qt 6 (Windows/Linux/macOS). El script de build Qt, antes `build-qt.ps1` en la raíz, vive ahora en `scripts\build-qt.ps1`.


Fecha de medición: **2026-12-27, 20:25–21:14 (UTC-06:00)** (GUI/RAM: 20:25–20:47; tiempos de
compilación: 20:50–21:14). Todas las cifras son mediciones locales en esta máquina, salvo las que
se marcan explícitamente como "documentado" (no re-medidas).
Los datos en bruto y los scripts usados están en
`C:\Users\edom_\AppData\Local\Temp\opencode\analysis-blood\` (fuera del proyecto; no se modificó
código fuente de ninguno de los tres proyectos; los builds se hicieron en copias aisladas dentro
de `analysis-blood\buildbench\`).

## 1. Veredicto corto

| Si la prioridad es... | Elegir | Motivo |
|---|---|---|
| Uso diario real, paridad funcional y equilibrio | **C++ Qt 6 raster (por defecto)** | ~50 MiB WS / 50.6 MiB privados, 2.38 MiB de exe, 33 escenas headless, backend real completo (salvo brechas listadas en `docs/PARITY.md`). Build: 82.9 s limpio (3 targets), 10.7 s incremental. Su coste es el payload Qt de 90.25 MiB. |
| Mínima RAM y mínimo disco, Windows-only | **C++ legacy GDI+ (`build\`)** | 21.5–22.8 MiB WS, 9.5 MiB privados, payload 11.28 MiB. Sin animaciones ni GPU; es el build de comparación (117 s por build, sin incremental). |
| Mínimo exe único + ecosistema Rust | **Rust original v0.2.1** | 22.44 MiB en un solo exe, 41.6–42.6 MiB WS, 16–17 MiB privados, arranque 28–61 ms y paridad completa (updater, jump hosts, forwarding, import/export...). Build release: 8m47s limpio y 3m47–4m16s incremental. |
| GPU / 2x | **C++ Qt con `--render gl`** | 4.26 ms/frame en pantalla frente a 8.25 ms raster (documentado), a cambio de 156–159 MiB WS y +0.3 s de arranque. |

**Blood** es un *vertical slice* funcional y compilable, no un reemplazo todavía: pesa menos que
Rust (exe 8.52 MiB; 6.07 MiB con `--opt z --lto full`), tiene ~1/12 del código (10 archivos `.blood`,
5,860 líneas no vacías, 296,667 B) y es el que **compila más rápido con diferencia** (38.6 s en frío
release, 7.5–7.9 s incremental semántico), pero es el que **más RAM residente consume de las tres**
(92.2–97.6 MiB WS; 86.6–89.3 MiB privados = 1.8–2.0× Qt raster, 2.2× Rust, 4.0–4.5× GDI+), carga
`d3d12.dll`/`dxgi.dll`/`D3D12Core.dll` desde el arranque, corre en un solo hilo de UI, depende de `assets\fonts` externos
con ruta absoluta hardcodeada de respaldo, es subsistema consola (CUI) y le falta aproximadamente
la mitad de las funciones del producto (forwarding, jump hosts, import/export, updater, keychain,
persistencia de settings/workspace, multi-pestaña/Split, hilos, etc.). Sirve como apuesta de
lenguaje/experimento; hoy no sustituye ni a C++ ni a Rust.

## 2. Artefactos medidos y procedencia

| Implementación | Binario medido | Bytes | SHA-256 (16 hex) | Mtime |
|---|---|---:|---|---|
| C++ Qt 6 raster/GL | `build-qt\rustyterm.exe` | 2,497,701 | `3167638516591D5E` | 2026-12-27 20:29:15 |
| C++ legacy GDI+ | `build\rustyterm.exe` | 4,862,464 | `2C814E27CA28059B` | 2026-12-27 17:49:15 |
| C++ bundle 1 archivo | `dist\RustyTerm-0.2.1-x64.exe` | 39,431,791 | `1B9673658EC58D51` | 2026-12-27 20:29:29 |
| Rust original v0.2.1 (empaquetado) | `RustProjects\rustyterm\dist\rustyterm-0.2.1-windows-x64.exe` (copia en temp como `rust\rustyterm.exe`) | 23,526,912 | `59BF27B8E8221A20` | 2026-12-26 21:25:18 |
| Rust release (build limpio de hoy, árbol actual) | `analysis-blood\buildbench\rust-src\target\release\rustyterm.exe` | 23,570,432 | `342698159C107A8D` | 2026-12-27 21:05:52 |
| Blood release | `BloodProjects\rustyterm\target\rustyterm.exe` (= `rustyterm-release.exe`) | 8,938,496 | `454DF16BE3EC3C2C` | 2026-12-27 17:30:10 |
| Blood release (build fresco) | `analysis-blood\blood-build\rustyterm.exe` | 8,938,496 | `4AAA06E4CDBAD1BC` | 2026-12-27 20:39 |
| Blood release `--opt z --lto full` | `analysis-blood\blood-build-ltoz\rustyterm.exe` | 6,369,280 | — | 2026-12-27 20:41 |

Hechos importantes sobre los artefactos:

- **`C:\Users\edom_\RustProjects\rustyterm\target` no existe** al empezar la medición (0 B;
  el README de Blood documenta que llegó a ocupar 77.28 GB con debug + release). Por tanto **no se
  pudo usar `target\release\rustyterm.exe`** para el runtime. Se usó la copia empaquetada sin cambios
  `dist\rustyterm-0.2.1-windows-x64.exe` (23,526,912 B, idéntico byte a byte al `rustyterm.exe`
  dentro de `dist\rustyterm-0.2.1-windows-x64.zip`, SHA-256 `59bf27b8…` que coincide con
  `dist\SHA256SUMS.txt`). Es el binario release "raw" que empaqueta `scripts\package-windows.ps1`.
  Después, para medir tiempos de compilación (§7.1), se compiló el árbol actual en una copia
  aislada: produce un exe de **23,570,432 B (22.48 MiB)**, 43,520 B más que el de `dist` porque el
  árbol (`Cargo.lock` y fuentes con mtime 12/26 22:08) es posterior al empaquetado (21:25).
- **El proyecto C++ estuvo en edición concurrente durante esta sesión**: `src\platform.h`,
  `src\platform_win32.cpp`, `qt\platform_qt.cpp`, `qt\main_qt.cpp` y `CMakeLists.txt` cambiaron
  entre 20:24 y 20:29; `build-qt\rustyterm.exe` se reconstruyó a las 20:29:15 (2,494,253 →
  2,497,701 B), `dist\RustyTerm-0.2.1-x64.exe` a las 20:29:29, y `BENCHMARKS.md`, `README.md` y
  `docs\PARITY.md` se reescribieron a las 20:30:44. El exe legacy GDI+ (17:49) y el binario Blood
  de `target` (17:30) no cambiaron durante la sesión.
- Los benchmarks de C++ se ejecutaron con el exe actual (20:29). Las corridas GUI "fresh" de Qt se
  hicieron dos veces: la primera (20:27–20:28) con el exe anterior (2,494,253 B) y la segunda
  (20:40–20:42) con el actual; ver la salvedad de geometría de ventana en §6.
- **Blood compila desde el código actual** en copia aislada: release frío (caché de objetos vacía)
  38.6 s → 8,938,496 B (mismo tamaño que `target`); en el proyecto original con caché tibia: release
  20.7 s, dev 12.85 s → 17,452,544 B, `--opt z --lto full` 71.1 s → 6,369,280 B (detalle en §7.1).
  El README de Blood cita 8,917,504 B (release) y 16,955,392 B (debug), cifras de una revisión
  anterior; el código creció después (p. ej. `vault.blood` y `app.blood`).

## 3. Metodología

Máquina: Windows 11 Home 10.0.26300 x64, AMD Ryzen 5 5600H (6 núcleos / 12 hilos), 13.9 GiB RAM,
AMD Radeon iGPU + NVIDIA RTX 3050 Ti Laptop, monitor primario 1920×1080 al 125 % (DPR 1.25),
2 monitores. Sin procesos `rustyterm`/`blood`/`dev_server` previos.

Scripts propios (todos en `analysis-blood\`):

- `measure-gui.ps1` — harness GUI calcado de `scripts\bench_qt.ps1` y `scripts\measure.ps1`:
  proceso fresco por corrida con `RUSTYTERM_DATA_DIR` aislado; cronómetro desde `Process.Start`
  hasta `MainWindowHandle != 0` (sondeo 10 ms) y, además, hasta la primera ventana **realmente
  visible** del PID con ≥600×400 px (evita la ventana auxiliar de 5×5 `Rune Event Target` de Rust);
  settle de 1.8 s; 5 muestras cada 250 ms de `WorkingSet64` y `PrivateMemorySize64` (mediana por
  corrida); `PeakWorkingSet64`, handles, hilos, módulos cargados y módulos GPU; luego delta de
  `TotalProcessorTime` durante 4 s (CPU idle). Cierre con `CloseMainWindow`/kill.
  Repeticiones: **5 corridas** por estado de onboarding/locked, **3 corridas** por demo (7 en total
  para Rust demo por varianza), **5 corridas** para Blood workspace.
- `blood-workspace.ps1` — como el anterior pero desbloquea Blood con automatización de teclado
  (ventana al frente, Tab, `change-me-12345`, Enter) sobre una copia del vault y captura pantalla
  para verificar el estado.
- `cpp-headless.ps1` — benchmarks headless de C++: `--scene <s> --bench-frames 60 --scale 1|2
  --size 1280x800` para las 33 escenas, y `--scene <s> --snap out.png --size 1280x800 --scale 2`
  cronometrado (33 escenas Qt; 5 escenas × 3 rondas GDI+). Salidas PNG solo en `analysis-blood\cpp-snaps\`.
- `probe-windows.ps1` / `probe-dpi.ps1` — inspección de ventanas reales (título, clase, tamaño
  físico con proceso DPI-aware, DPI).
- `buildbench\rust-build-bench.ps1` — tiempos de compilación de Rust: `cargo build --release
  --locked --no-default-features -p rustyterm` (limpio, sin cambios, incremental en `apps\desktop`
  e incremental en `rustyterm-core`), cada uno con `Stopwatch` de pared y log propio. El resto de
  builds (C++ Qt, C++ legacy, Blood) se cronometró igual alrededor de su script/comando.

Estados comparados:

| Estado | C++ Qt / GDI+ | Rust | Blood |
|---|---|---|---|
| **Fresh onboarding** | directorio de datos vacío → pantalla de crear vault | igual | igual (`Onboarding`) |
| **Locked** | `vault.db` copiado del fixture Rust `opencode\rt-rust-seed\vault.db` (creado por Rust, contraseña `change-me-12345`) → pantalla de desbloqueo | igual | igual (`Locked`) |
| **Demo workspace** | `--demo` | `RUSTYTERM_DEMO=1` | **no soportado** (sin flags ni modo demo) |
| **Workspace real** | no medido (requiere copia UI) | no medido | desbloqueado por teclado con el fixture → workspace con `local-dev` |

Código y disco: contaje con PowerShell (`Get-Content`, líneas totales y no vacías, bytes exactos)
sobre `src/**` + `qt/**` (C++), `apps/**` + `crates/**` `*.rs` (Rust) y `src/*.blood` (Blood);
excluidos `build*`, `target`, `third_party`, `dist`, `.git`, `assets`, `snapshots`, tests de C++
(`tests/`). Tamaños con `Get-Item`/`Measure-Object Length`.

Tiempos de compilación (§7.1): cada implementación se copió a `analysis-blood\buildbench\`
(`cpp-qt`, `cpp-legacy`, `rust-src`, `blood-src`) para no tocar los directorios de build reales ni
el código fuente; las copias C++ son del árbol de las 20:50 (posteriores a las ediciones de
20:24–20:29), `rust-src` del árbol actual sin `.git`/`target`/`dist`/`docs`, y `blood-src` de
`src`+`assets`+`scripts`+`package.*`. Todos los tiempos son **tiempo de pared** con
`System.Diagnostics.Stopwatch` alrededor del comando completo (incluye arranque de PowerShell,
configuración, enlazado y, en Qt, `windeployqt`). "Limpio" = sin objetos previos del proyecto
(`build-qt\`/`build\`/`target\` ausentes; en Blood, caché de objetos vacía vía `--db`); "sin
cambios" = repetir el comando tal cual; "incremental" = tocar un archivo del proyecto y reconstruir.
El build de Rust se ejecutó con la máquina sin otras tareas pesadas propias (solo el compilador),
con el registro de crates y el checkout git de Rune ya en la caché local de Cargo.

Limitaciones del método (ver §11): sin benchmark de render headless en Blood ni en el release de
Rust (los benchmarks de pintado de Rust no se re-ejecutaron; los tiempos de compilación de las tres
sí se midieron, §7.1); el estado "workspace" de Blood no es equivalente al demo workspace de
C++/Rust (datos distintos); y la geometría de ventana de Qt cambió entre tandas por una causa
externa al binario.

## 4. Código fuente

### 4.1 Totales (medidos el 2026-12-27 ~20:47)

| Métrica | C++ (`src/**` + `qt/**`) | Rust original (`apps/**` + `crates/**`) | Blood (`src/*.blood`) |
|---|---:|---:|---:|
| Archivos de aplicación | **49** (45 `src` + 4 `qt`) | **105** `.rs` | **10** `.blood` |
| Líneas totales (incl. vacías) | **18,127** | **71,557** | **6,229** |
| Líneas no vacías | **16,798** | **67,236** | **5,860** |
| Bytes | **844,190 B (0.81 MiB)** | **2,559,835 B (2.44 MiB)** | **296,667 B (0.28 MiB)** |
| Líneas solo-comentario (`//`) | — | — | 328 |
| Tests en el árbol | 4 archivos / 863 líneas / 46,391 B en `tests/` | colocados en crates (`tests/`, `#[cfg(test)]`) | colocados en 5 de los 10 archivos (11 bloques `test "..."`) |

Cifras documentadas y conciliación:

| Fuente | C++ | Rust | Nota |
|---|---|---|---|
| `BENCHMARKS.md` / `README.md` (actualizados 20:30:44) | 49 archivos / **18,014 líneas** / **838,244 B** | 105 / **67,236** / 2,559,835 B | C++ quedó desfasado por las ediciones de 20:24–20:29 (+113 líneas, +5,946 B). |
| Medición propia | 49 / **18,127** / **844,190 B** | 105 / **71,557** totales (**67,236** no vacías) / 2,559,835 B | **Ojo: la cifra de "líneas" de BENCHMARKS no usa el mismo criterio en ambas columnas.** El 67,236 de Rust coincide exactamente con líneas **no vacías**; el 18,014 de C++ coincide con líneas **totales** (hoy 18,127). |
| Solo `src/**` (C++) | 45 / 16,795 totales (15,557 no vacías) / 787,268 B | — | Docs legacy: 45 / 16,788 / 786,841 B (+7 líneas, +427 B por la edición de `src\platform.h`/`platform_win32.cpp`). |
| README de Blood (escrito antes del rebuild de las 17:30) | — | — | 10 archivos / **5,726 líneas** (criterio no vacías; hoy 5,860: +138 por crecimiento de `app`, `ssh`, `vault`; `ui` y `ssh_sftp` no cambiaron). |

Relaciones: Blood tiene el **8.7 %** de las líneas totales y el **11.6 %** de los bytes de Rust, y
el **34.4 %** de las líneas y **35.1 %** de los bytes de C++. C++ tiene el **25.3 %** de las líneas
y el **33.0 %** de los bytes de Rust. Si se comparan solo líneas no vacías: C++ 16,798, Rust 67,236,
Blood 5,860 (Blood = 8.7 % de Rust, 34.9 % de C++).

### 4.2 Desglose por módulo

C++ (sin tests): `src/backend` 10 archivos / 3,099 líneas / 145,764 B; `src/ui` 14 / 7,686 /
362,184 B; `qt/` 4 / 1,332 / 56,922 B; resto de `src/` 21 archivos (app, live, estado, tema, etc.).

Rust (`.rs`, incluye tests y ejemplos):

| Crate / app | Archivos | Líneas totales | No vacías | Bytes |
|---|---:|---:|---:|---:|
| `apps/desktop` (UI Rune) | 29 | 34,796 | 33,061 | 1,248,121 |
| `crates/rustyterm-vault` | 28 | 13,810 | 12,921 | 495,167 |
| `crates/rustyterm-ssh` | 15 | 6,976 | 6,450 | 235,942 |
| `crates/rustyterm-app` | 12 | 6,319 | 5,901 | 223,837 |
| `crates/rustyterm-updater` | 11 | 5,838 | 5,415 | 219,811 |
| `crates/rustyterm-terminal` | 5 | 3,093 | 2,821 | 114,432 |
| `crates/rustyterm-core` | 5 | 725 | 667 | 22,525 |

Blood (todo `src/*.blood`; no hay código generado en el proyecto, y no hay `build.rs` ni scripts de
generación: los 10 archivos son fuente propia; el código de UI, VT, SQLite, cripto, red y SFTP que
no es de la app viene de paquetes Blood `pkg/ui`, `ui.app`, `vt`, `bsqlite`, `ansi`, `fuzzy`,
`semver` y `std`, versionados fuera del repo en `bloodshot\repo\target\win`):

| Archivo | Bytes | Líneas | No vacías | Comentario | Rol |
|---|---:|---:|---:|---:|---|
| `src/ui.blood` | 96,825 | 1,506 | 1,453 | 54 | Vistas (onboarding, unlock, workspace, sidebar, Files SFTP, overlays) |
| `src/ssh.blood` | 51,260 | 1,236 | 1,150 | 86 | Cliente SSH-2 (KEX, host key, chacha20-poly1305, password/ed25519, shell) + tests |
| `src/app.blood` | 47,340 | 1,142 | 1,092 | 58 | Estado, `Msg`, `update`, acciones vault/SSH, TOFU, SFTP, filtros |
| `src/vault.blood` | 43,106 | 879 | 824 | 54 | SQLite vía bsqlite, schema v1, KDF, CRUD, key trust + tests |
| `src/ssh_sftp.blood` | 18,820 | 472 | 444 | 13 | Cliente SFTP v3 + test |
| `src/crypto.blood` | 14,798 | 335 | 300 | 31 | HChaCha20/XChaCha20-Poly1305, Argon2id, sealed blobs, base64 + tests |
| `src/core.blood` | 14,264 | 412 | 367 | 17 | Tipos de dominio, validación, IDs, settings |
| `src/theme.blood` | 8,215 | 194 | 182 | 13 | Tokens Navy & Azure |
| `src/main.blood` | 1,428 | 32 | 29 | 1 | Entry point, registro de fuentes, bucle `ui.app.Runner` |
| `src/term_tests.blood` | 611 | 21 | 19 | 1 | 1 test de cursor/wrap de `pkg/vt` |
| **Total** | **296,667** | **6,229** | **5,860** | **328** | |

## 5. Peso en disco

| Métrica | C++ Qt 6 | C++ legacy GDI+ | Rust v0.2.1 | Blood (release por defecto) | Blood `--opt z --lto full` |
|---|---:|---:|---:|---:|---:|
| Ejecutable | **2,497,701 B (2.38 MiB)** | 4,862,464 B (4.64 MiB) | 23,526,912 B (22.44 MiB)¹ | **8,938,496 B (8.52 MiB)** | 6,369,280 B (6.07 MiB) |
| Archivos runtime requeridos | 57 más (38 DLLs + `platforms\qwindows.dll` + `styles\qmodernwindowsstyle.dll` + `assets\` 15 archivos + `.qt\` 2 archivos) | `libcrypto-3-x64.dll` 5,501,270 B + `assets\` 1,459,884 B | ninguno (un solo exe; fuentes y assets embebidos) | `assets\fonts\*.ttf` 7 archivos = 1,155,748 B (1.10 MiB) + `VCRUNTIME140.dll` del sistema (123,472 B, v14.50) | igual |
| **Payload runtime total** | **94,635,387 B (90.25 MiB, 58 archivos)** | **11,823,618 B (11.28 MiB)** (exe + DLL + assets) | **23,526,912 B (22.44 MiB, 1 archivo)** | **10,094,244 B (9.63 MiB)** (exe + fuentes; +icono/licencias = 10,100,453 B) | **7,525,028 B (7.18 MiB)** |
| Distribución de 1 archivo | `dist\RustyTerm-0.2.1-x64.exe` **39,431,791 B (37.61 MiB)** (zlib + lanzador; extrae ~90.25 MiB en el primer arranque) | — | ya es 1 exe; ZIP 12,071,313 B (11.51 MiB), instalador 10,150,204 B (9.68 MiB) | no hay bundle de 1 archivo | no hay |
| Artefactos de build en disco | `build-qt\` 126,137,173 B (120.29 MiB, 207 archivos) | `build\` 30,039,626 B (28.65 MiB, 55 archivos); `third_party\` 25.35 MiB | **`target\` ausente en origen (0 B)**; un build limpio solo-release en copia ocupa 1,042.1 MiB (2,509 archivos); documentado 77.28 GB (target antiguo con debug+release); `dist\` 87.23 MiB | `target\` 24.16 MiB (13 archivos: 2 exes iguales, PDB 6.81 MB, 9 PNG); caché de objetos de Blood (global, fuera del proyecto) 1.2 GiB | — |
| Fuentes propias | 844,190 B | 787,268 B (`src` solo) | 2,559,835 B | 296,667 B | 296,667 B |

¹ 23,526,912 B es el exe empaquetado en `dist\` (v0.2.1, usado para runtime). El build limpio de
hoy desde el árbol actual produce **23,570,432 B (22.48 MiB)**, 43,520 B más (§2, §7.1).

Notas de peso:

- **Qt**: el exe es el más pequeño de los tres, pero el payload real (90.25 MiB) es 4.0× el de Rust y
  8.0× el legacy; dominan ICU (`libicudt79.dll` 33.57 MB), `Qt6Gui` 10.78 MB, `Qt6Widgets` 7.83 MB,
  `Qt6Core` 7.48 MB, `libcrypto-4-x64.dll` 5.68 MB. El bundle de 1 archivo (37.61 MiB) es la opción
  práctica de distribución, a cambio de ~1.2 s de extracción inicial y ~90 MiB en `%LOCALAPPDATA%`.
- **Legacy GDI+**: payload mínimo real (11.28 MiB) con el exe más grande que Qt (4.64 MiB).
- **Rust**: un único exe de 22.44 MiB sin DLLs ni assets; el ZIP/instalador pesan ~10–12 MB porque
  el exe es muy compresible.
- **Blood**: el exe de 8.52 MiB es 2.6× más pequeño que Rust y 3.6× más grande que Qt; pero **no es
  autocontenido**: las 7 fuentes TTF se cargan de `assets\fonts` por ruta relativa al cwd (o
  `..\assets\fonts`) y, si no existen, de la ruta absoluta hardcodeada
  `C:\Users\edom_\BloodProjects\rustyterm\assets\fonts\` (`src\main.blood:fonts_base`). En otra
  máquina/carpeta sin `assets\fonts` en el cwd, la tipografía fallaría. Importa solo DLLs de
  sistema (`KERNEL32`, `USER32`, `d3d12`, `dcomp`, `dwmapi`, `DWrite`, `dxgi`, `IMM32`, `ole32`,
  `OLEAUT32`, `WS2_32`, `bcrypt`, api-ms UCRT y `VCRUNTIME140`). El PDB (6.81 MB) no es runtime.
  Con `--opt z --lto full` el payload baja a 7.18 MiB (25.5 % menos que el release por defecto de
  Blood y 68 % menos que Rust), a cambio de 71.1 s de build (frente a 38.6 s en frío del release
  por defecto; §7.1).
- Peso del proyecto completo: Rust sin `.git`/`target` 110.92 MiB (de ellos `dist` 87.23 MiB);
  Blood sin `target` 1.43 MiB (32 archivos, incluido `.slim`); C++ `src`+`qt`+`assets`+`snapshots`
  ~8.5 MiB (sin builds).

## 6. RAM, CPU y arranque (GUI)

### 6.1 Onboarding fresco (directorio de datos vacío; 5 corridas por variante)

Medianas (rango entre corridas). Ventana = tamaño físico cliente de la ventana real.

| Variante | WS (MiB) | Privada (MiB) | Pico WS (MiB) | Hilos / Handles | Módulos GPU | Arranque→ventana (ms) | Ventana real visible (ms) | CPU idle 4 s (s) | Ventana cliente |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| **C++ Qt raster** (exe 20:29, corrida 20:40) | **47.21** (47.11–47.27) | 48.33 (47.80–48.39) | 47.21 | 10 / 354 | 4 | 216.6 (214.7–233.1) | 215.3 | 0.0312 (0–0.0469) | 1022×634 lógicos = 1278×792 px ⚠ |
| C++ Qt raster (exe previo 20:04, corrida 20:27) | 49.46 (49.42–49.56) | 50.61 (50.38–50.61) | 49.46 | 10 / 354 | 4 | 202.2 (199.3–216.2) | 208.2 | 0.0312 (0.0156–0.0625) | 1280×800 lógicos = 1600×1000 px |
| C++ Qt GL `--render gl` (exe 20:29) | 150.02 (149.92–150.06) | 214.46 (214.28–214.67) | 153.62 | 14 / 469 | 6 | 494.0 (492.0–528.4) | 493.8 | 0.0156 (0–0.0469) | 1022×634 lógicos ⚠ |
| C++ Qt GL `--render gl` (exe previo) | 156.28 (156.16–156.42) | 225.11 (224.91–225.19) | 161.69 | 14 / 469 | 6 | 510.7 (496.4–590.5) | 510.6 | 0.0312 (0.0156–0.0469) | 1280×800 lógicos |
| **C++ legacy GDI+** | **21.82** (21.81–21.88) | **9.45** (9.44–9.60) | 28.19 | 5 / 183 | 0 | 44.9 (30.4–233.3)¹ | 44.8 | 0.0156 (0.0156–0.0312) | 1280×800 lógicos = 1600×1000 px |
| **Rust v0.2.1** | **41.64** (41.56–41.79) | **16.27** (16.22–16.51) | 42.11 | 27 / 277 | 0 | **30.8** (30.0–46.7)² | **61.2** (59.1–61.7) | **0.0000** | 1280×800 lógicos = 1600×1000 px |
| **Blood release** | **92.84** (92.75–92.91) | **86.89** (86.88–87.03) | 92.84 | 13 / 679 | 3 | 153.8 (138.5–158.8) | 153.7 (138.4–158.7) | **0.0000** (0–0.0312) | 1280×778 lógicos = 1600×973 px |

¹ La primera corrida de legacy (233 ms) fue arranque en frío tras horas sin ejecutarse (escaneo de
Defender); las 4 siguientes: 30.4, 44.9, 44.6, 58.5 ms. Igual pasó con el primer arranque del Blood
recién copiado (235 ms en el piloto; mediana luego 154 ms) y con Rust copiado a temp (688 ms en el
piloto; luego 30.8 ms). Son artefactos de primera ejecución, no del binario.
² `MainWindowHandle != 0` en Rust lo dispara la ventana auxiliar visible de 5×5 `Rune Event Target`
(creada a ~68 ms antes de que `RuneWindow` «RustyTerm» sea visible); la ventana real de la app es
visible a los ~61 ms de mediana. Para C++/Blood la ventana real es la primera.

⚠ **Salvedad de geometría de ventana (C++ Qt)**: el mismo exe `31676385…` abrió a 1294×838
(medida virtualizada) = 1618×1047 px físicos (cliente 1600×1000 = 1280×800 lógicos) en las corridas
`locked` y `demo` de 20:31–20:35, pero a 1296×839 px físicos (cliente 1278×792, 1022×634 lógicos,
DPR 1.25) en las corridas `fresh` de 20:40–20:42 y en sondeos posteriores (20:43–20:44), mientras
Rust/legacy/Blood mantenían 1600×1000/973 px. El log de la app (`%TEMP%\rustyterm-ui.log`) reporta
`screen=1536x864 dpr=1.25 avail=1536x816` y `canvas=raster size=1022x634 dpr=1.25`. Coincide con un
cambio externo de escalado/DPI del escritorio durante la sesión (no del binario, que no cambió) y
explica ~2 MiB menos de WS y ~6 MiB menos en GL por tener ~36 % menos píxeles. Por eso la
comparación principal de RAM se hace con los estados `locked` y `demo` a 1280×800 lógicos (§6.2).

### 6.2 Locked (fixture de vault creado por Rust; 5 corridas; todos a 1280×800 lógicos)

| Variante | WS (MiB) | Privada (MiB) | Pico WS (MiB) | Hilos / Handles | Módulos GPU | Arranque→ventana (ms) | CPU idle 4 s (s) |
|---|---:|---:|---:|---:|---:|---:|---:|
| **C++ Qt raster** | **50.23** (50.21–50.41) | 50.57 (50.44–50.59) | 50.23 | 10 / 359 | 4 | 220.9 (198.7–237.1) | 0.0156 (0–0.0781) |
| **C++ legacy GDI+** | **22.83** (22.82–22.88) | **9.61** (9.59–9.72) | 29.21 | 5 / 188 | 0 | **50.0** (34.3–56.6) | 0.0000 (0–0.0156) |
| **Rust v0.2.1** | **42.49** (42.36–42.52) | **16.52** (16.41–16.82) | 42.73 | 27 / 282 | 0 | **31.1** (26.6–50.6) (ventana real 66.4) | **0.0000** |
| **Blood release** | **92.20** (92.18–92.30) | **86.59** (86.59–86.73) | 92.20 | 13 / 677 | 3 | 144.2 (139.5–152.9) | **0.0000** |

### 6.3 Demo workspace (C++ `--demo`, Rust `RUSTYTERM_DEMO=1`; 3 corridas, 7 para Rust; 1280×800 lógicos)

| Variante | WS (MiB) | Privada (MiB) | Pico WS (MiB) | Hilos / Handles | Módulos GPU | Arranque→ventana (ms) | CPU idle 4 s (s) |
|---|---:|---:|---:|---:|---:|---:|---:|
| **C++ Qt raster** | **49.74** (49.72–49.93) | 50.57 (50.47–50.66) | 49.74 | 10 / 353 | 4 | 229.7 (198.3–233.7) | 0.0312 (0–0.0625) |
| C++ Qt GL | 158.77 (158.73–158.92) | 226.38 (226.31–226.57) | 163.72 | 14 / 468 | 6 | 504.1 (484.5–529.2) | 0.0312 (0.0156–0.0625) |
| **C++ legacy GDI+** | **21.50** (21.46–21.51) | **9.53** (9.49–9.61) | 27.80 | 5 / 180 | 0 | **44.6** (31.1–54.4) | 0.0000 (0–0.0156) |
| **Rust v0.2.1** | **42.6** (5 de 7 corridas: 42.5–42.7; 2 atípicas: 50.3 y 50.5) | **17.3** (17.2–17.4; atípicas 25.3/25.5) | 43.2 | 22–23 / 272 | 0 | **30.1** (28.4–50.9); ventana real 73.9 | **0.0000** |
| **Blood** | **no soportado** (sin `--demo` ni `RUSTYTERM_DEMO`) | — | — | — | — | — | — |

Rust demo se corrió 3 + 4 veces porque las 2 primeras corridas de la primera tanda midieron
~50.4 MiB WS / ~25.4 MiB privados y las 5 restantes ~42.6 / 17.3; la mediana de las 7 corridas es
42.6 MiB WS / 17.3 MiB privados, coherente con los 43.0 / 17.3 MiB documentados en BENCHMARKS.

### 6.4 Blood workspace real (desbloqueado por teclado sobre el fixture; 5 corridas)

| Métrica | Valor (mediana, rango) |
|---|---|
| Working set | **97.56 MiB** (91.97–97.66; una corrida atípica 91.97) |
| Private bytes | **89.25 MiB** (83.56–89.41) |
| Pico WS | **161.54 MiB** (155.88–161.66) — incluye el Argon2id de 64 MiB del desbloqueo |
| Hilos / handles | 15 / 707 |
| Arranque hasta ventana locked (ms) | 152.2–157.5 ms |
| CPU idle 4 s | 0.0000 s |
| Pantalla verificada | `analysis-blood\shots\blood-workspace-run*.png` (sidebar con `local-dev`, "Vault unlocked", sin sesión activa) |

No hay equivalente medido para C++/Rust en workspace real con el mismo vault (el demo workspace de
C++/Rust usa datos sintéticos); la comparación de referencia es contra sus demos: Blood 97.56 vs
Rust demo 42.6 (2.29×), Qt raster demo 49.74 (1.96×), legacy demo 21.5 (4.54×) y Qt GL demo 158.77
(0.61×).

### 6.5 Lectura de RAM/CPU

- **Working set (onboarding/locked, 1280×800 lógicos)**: legacy GDI+ 21.8–22.8 MiB < Rust
  41.6–42.5 MiB < Qt raster 49.5–50.2 MiB < Blood 92.2–92.8 MiB < Qt GL 150–156 MiB.
  Blood usa **2.2× el WS de Rust**, **1.8–1.9× el de Qt raster** y **4.0–4.3× el de GDI+**.
- **Memoria privada**: legacy 9.5 MiB < Rust 16.3–16.5 MiB < Qt raster 50.6 MiB < Blood
  86.6–86.9 MiB < Qt GL 214–225 MiB. Blood compromete **5.3× la memoria privada de Rust** y
  **1.7× la de Qt raster**. Su WS (92.8) supera a su privada (86.9) porque ~6 MiB son páginas
  compartidas de DLLs del sistema; Qt tiene privada ≈ WS.
- **Hilos**: Rust 27 (runtime tokio + workers), Qt 10 (14 con GL), Blood 13 (15 en workspace),
  legacy 5. Handles: Blood 677–707 (host D3D12/DirectWrite y muchas fuentes/objetos GDI),
  Qt 353–359, Rust 277–282, legacy 183–188.
- **Módulos GPU**: Blood carga `d3d12.dll`, `dxgi.dll`, `D3D12Core.dll` (3) incluso en pantalla
  idle; Qt raster importa/carga `d3d11.dll`, `d3d12.dll`, `dxgi.dll`, `d3d9.dll` (4) sin usar GL;
  Qt GL añade `opengl32.dll` + `atio6axx.dll` (6); legacy y Rust release: 0.
- **CPU idle en 4 s**: 0.0000 s en Rust y Blood; 0–0.0156 s legacy (timer de 30 ms); Qt
  0.0156–0.0312 s de mediana (máx. 0.078 s = 2 % de un núcleo) por su timer de 16 ms que solo
  repinta con cambios. Todo es ruido de temporizadores, no carga de fondo.
- **Coincidencia con lo documentado**: Rust (41.7 onb. / 42–43 demo, 16.2–17.3 priv) reproduce
  BENCHMARKS. Qt raster 49.5–50.2 WS / 50.6 priv reproduce 49.3–49.2 / 50.6; Qt GL 156–159 WS /
  225–226 priv reproduce 156–159 / 225–227. legacy 21.8–22.8 / 9.5–9.6 reproduce 21.4–21.0 / 9.3–9.4.
  Blood locked 92.2 / 86.6 reproduce el README (92.1 / 86.8).

## 7. Velocidad: arranque, render y builds

| Métrica | C++ Qt 6 raster | C++ Qt GL | C++ legacy GDI+ | Rust v0.2.1 | Blood |
|---|---:|---:|---:|---:|---:|
| Arranque a ventana — fresh onboarding (mediana, ms) | 202–217 (según build/geometría) | 494–511 | 44.9 (30–59 en caliente) | 30.8 (real 61.2) | 153.8 |
| Arranque a ventana — locked (ms) | 220.9 | — | 50.0 | 31.1 (real 66.4) | 144.2 |
| Arranque a ventana — demo (ms) | 229.7 | 504.1 | 44.6 | 30.1 (real 73.9) | n/a |
| Arranque — documentado (demo / live, ms) | 170–194 / 172 | 431–465 / 431 | 32.5 / 92.6 | 28.2 / 55.0 | — |
| Pintado headless 1280×800@1x, 33 escenas (mediana) | **6.11 ms** (1.74–7.90) — doc 5.96 | — | — | n/a | n/a |
| Pintado headless 2560×1600@2x, 33 escenas (mediana) | **20.18 ms** (8.53–23.17) — doc 18.96 | — | — | n/a | n/a |
| Snapshot headless 1280×800@2x, proceso completo (mediana) | **284.1 ms** (33 escenas; 237.9–313.5) — doc 263.9 | — | **168.7 ms** (15 corridas; 134.8–201.3) — doc 162.7 | n/a (release sin flags) | n/a |
| Pintado en pantalla por frame (paleta abierta, 1280×800 lógico) | doc 8.25 ms; log 20:04: 13.49 ms | doc **4.26 ms**; log 20:04: 3.89 ms | — (doc: 76.3 ms render completo 1x) | — | no medible sin instrumentar |
| Benchmark headless | `--scene/--snap/--bench-frames/--list-scenes` (33 escenas) | igual | `--scene/--snap` | Solo en builds **debug/dev** (`--scene/--snap/--tree`); el release ignora esos flags | **ninguno** |
| Build (medido esta sesión; ver §7.1) | limpio **82.9 s** (3 targets + `windeployqt`); incremental 10.7 s; sin cambios 0.9 s | igual que raster | limpio **117.1 s**; sin incremental (siempre completo) | limpio **527.2 s (8m47s)**; incremental release 227.6–256.4 s (3m47–4m16s); sin cambios 2.5 s | frío **38.6 s**; incremental semántico 7.5–7.9 s; sin cambios 4.2 s; dev 12.9–16.4 s; LTO+z 71.1 s |

Notas de velocidad:

- **Arranque**: Rust es el más rápido (ventana real a ~60–75 ms; `MainWindowHandle` a ~30 ms por la
  ventana auxiliar), seguido de legacy GDI+ (30–57 ms), Blood (138–159 ms), Qt raster (~200–234 ms)
  y Qt GL (~490–530 ms). Blood arranca ~4–5× más lento que Rust/legacy pero ~25 % más rápido que Qt
  raster y ~3.3× más rápido que Qt GL. El coste de Qt GL frente a raster (~0.28–0.30 s) es el
  contexto/FBO OpenGL en el driver AMD, igual que documenta BENCHMARKS.
- **Render C++** (re-medido con el exe 20:29): pintado software 6.11 ms de mediana a 1x (todas las
  escenas < 8 ms, dentro de 16.7 ms) y 20.18 ms a 2x; snapshot completo 284 ms (Qt) y 169 ms (GDI+),
  alineado con BENCHMARKS (5.96 / 18.96 / 263.9 / 162.7) con la variación normal de ±1–8 %.
- **Rust**: el release no expone benchs headless (`--scene/--snap/--tree` solo existen con la
  feature `devtools` de debug; el exe empaquetado usa `--no-default-features`). No se midió
  benchmark de pintado de Rust en esta sesión; BENCHMARKS lo declara `n/a` y que el render es
  "CPU-first Rune" (sin GPU en release).
- **Blood**: no tiene modo headless, ni `--help`, ni parseo de argumentos (`src\main.blood` ignora
  `argv`); `scripts\snap.ps1` solo hace captura de pantalla por `CopyFromScreen` y no mide frames.
  No se midió fps ni coste de pintado; no hay cifra que reportar y no se inventa. Su render es el
  host nativo `pkg/ui` + `ui.app` sobre D3D12/DirectWrite/graphics propio.
- **Interacción**: Blood ejecuta KDF (Argon2id 64 MiB), SQLite, handshake SSH y SFTP en el hilo de
  UI (README, confirmado en `app.blood`: `update` llama directamente a `create_vault/unlock_vault`
  y a las funciones SSH). En cada `unlock` la UI se congela durante el Argon2id; C++ y Rust usan
  hilos/workers y jobs. No se cronometró el tiempo de desbloqueo (el pico de 161.5 MiB de Blood en
  §6.4 es consistente con el KDF de 64 MiB).

### 7.1 Tiempos de compilación (medidos 2026-12-27, 20:50–21:14)

Todos los builds se ejecutaron en **copias aisladas** dentro de `analysis-blood\buildbench\`
(`cpp-qt`, `cpp-legacy`, `rust-src`, `blood-src`); los directorios de build reales de los proyectos
no se tocaron. Tiempo de pared (reloj de pared) del comando completo, con `Stopwatch`; la máquina
estuvo sin otras tareas pesadas propias durante cada medición.

| Implementación | Comando | Herramientas / versión | Tipo | Tiempo | Resultado |
|---|---|---|---|---:|---:|
| **C++ Qt 6** (Release) | `powershell -NoProfile -File build-qt.ps1` (configura `cmake -G Ninja -DCMAKE_BUILD_TYPE=Release` y `cmake --build build-qt -j 11`; 3 targets: `rustyterm`, `live_flow_qt_test`, `qt_ui_test`) | GCC **16.2.0** (MSYS2 UCRT64), CMake **4.5.2**, Ninja **1.13.2**, Qt **6.12.1** | **Limpio** (configure + 91 pasos + `windeployqt`) | **82.9 s** | exe 2,497,701 B (idéntico tamaño al de `build-qt\`); `build-qt\` 161 archivos |
| C++ Qt 6 | idem | idem | Sin cambios | **0.9 s** | `ninja: no work to do` + chequeo de `windeployqt` |
| C++ Qt 6 | idem | idem | Incremental (1 `.cpp`: `src\app.cpp`, comentario) | **10.7 s** | recompila 1 objeto, enlaza los 3 exes, `windeployqt` |
| **C++ legacy GDI+** | `powershell -NoProfile -File build.ps1` | g++ **16.2.0** (MinGW-Builds, `x86_64-posix-seh-rev1`, `scoop\apps\mingw\current`) | **Limpio = único** (un solo `g++` con todos los `.cpp`, sin objetos intermedios) | **117.1 s** (g++ reporta 116.5 s) | exe 4,862,464 B (mismo tamaño) + `libcrypto-3-x64.dll` + `assets\` |
| C++ legacy GDI+ | idem | idem | Incremental | **no existe**: cada ejecución recompila todo | — |
| **Rust** (release, sin devtools) | `cargo build --release --locked --no-default-features -p rustyterm` | cargo **1.101.0** (`6b5fa4792 2026-12-16`), rustc **1.101.0** (`4fe83d837 2026-12-22`), toolchain `1.101.0-x86_64-pc-windows-gnu` (fijado por `rust-toolchain.toml`), gcc/windres MinGW-Builds 16.2.0 para `build.rs`/`ring`; perfil `lto="fat"`, `codegen-units=1`, `opt-level="z"`, `strip=true`, `panic="abort"` | **Limpio** (`target\` vacío; registro de crates y checkout git de Rune ya en la caché local de Cargo, sin descargas) | **527.2 s (8m47s)** | exe **23,570,432 B (22.48 MiB)**; `target\` 1,042.1 MiB (2,509 archivos) |
| Rust | idem | idem | Sin cambios | **2.5 s** (cargo: 2.43 s) | — |
| Rust | idem | idem | Incremental en `apps\desktop\src\main.rs` (comentario) | **256.4 s (4m16s)** | recompila solo el crate `rustyterm` + enlace LTO completo; exe 23,570,432 B |
| Rust | idem | idem | Incremental en `crates\rustyterm-core\src\lib.rs` (comentario, crate base) | **227.6 s (3m47s)** | recompila core, vault, ssh, app y `rustyterm` + enlace LTO; exe 23,570,432 B |
| **Blood** (release) | `blood --db <carpeta vacía> build rustyterm.main -o out.exe --release` | Blood **0.0.23** (`#5451f8f8`, store vintage `#ce5d0f30`), Clang **23.1.7**, CRT MSVC 14.44.17.14 + WinSDK 10.0.26100 portables, paquetes `pkg/*` del `std-store` | **Frío** (caché de objetos vacía vía `--db`) | **38.6 s** | exe 8,938,496 B; caché nueva 1,191 archivos / 355.5 MiB |
| Blood (release) | `blood build rustyterm.main -o out.exe --release` (caché global por defecto, tibia, ruta nueva) | idem | Primera compilación en la copia | **33.2 s** | exe 8,938,496 B |
| Blood (release) | idem | idem | Sin cambios | **4.2 s** | exe 8,938,496 B |
| Blood (release) | idem | idem | Incremental cosmético (`src\app.blood`, solo comentario) | **4.3 s** | cache de IR: no recompila |
| Blood (release) | idem | idem | Incremental semántico (`src\app.blood`, cambio de literal) | **7.9 s** | exe 8,938,496 B |
| Blood (release) | idem | idem | Incremental semántico (`src\ui.blood`, cambio de literal) | **7.5 s** | exe 8,938,496 B |
| Blood (release `--opt z --lto full`) | `blood build rustyterm.main -o out.exe --release --opt z --lto full` (proyecto original, caché tibia) | idem | Incremental con LTO (no frío) | **71.1 s** | exe **6,369,280 B (6.07 MiB)** |
| Blood (dev) | `blood build rustyterm.main -o out.exe --dev` | idem | Primera en la copia (caché tibia) / incremental cosmético | **16.4 s** / **3.7 s** | exe 17,452,544 B (12.85 s en el proyecto original, caché totalmente caliente) |

Lectura de los tiempos de compilación:

- **Build limpio (de cero)**: Blood frío **38.6 s** ≪ C++ Qt **82.9 s** < C++ legacy **117.1 s** ≪
  Rust **527.2 s (8m47s)**. Rust tarda **6.4×** lo que Qt, **4.5×** lo que legacy y **13.7×** lo que
  Blood en frío; Qt tarda ~2.1× lo que Blood. El build limpio de Qt incluye configurar CMake,
  compilar los **tres** ejecutables (app + 2 tests) y desplegar el runtime con `windeployqt`; el
  legacy es un único `g++` que compila y enlaza todo de una pasada (~116 s de CPU de compilador);
  Rust domina por compilar **255** unidades (crates y build scripts) con `opt-level="z"` y, sobre
  todo, por el enlazado **fat LTO** final (~4–5 min del build limpio).
- **Incremental real (cambio semántico en un archivo)**: Blood **7.5–7.9 s** < Qt **10.7 s** ≪
  Rust **227.6–256.4 s (3m47–4m16s)**; legacy no tiene incremental. El incremental release de Rust
  es más lento que un build limpio completo de Blood, ~21–24× el incremental de Qt y ~29–33× el de
  Blood, porque cada cambio en la app (o en un crate base) dispara de nuevo el enlace fat LTO de un
  binario de 22 MiB. El "~9 s incremental" que cita `docs/DEVELOPMENT.md` es para builds **dev/test**
  (crate de app sin optimizar y sin LTO), no para el perfil release.
- **Sin cambios**: Qt 0.9 s, Rust 2.5 s, Blood 4.2 s (comprobación de frescura; en Blood el chequeo
  del plan cuesta ~4 s). Un toque de solo comentario en `app.blood` no recompila (4.3 s, cache de
  IR); en Rust cualquier toque de `main.rs` sí recompila y enlaza (256 s).
- **Cifras documentadas vs medidas**: Rust documentaba ~10–15 min de build limpio release → medido
  **8m47s** hoy (con dependencias ya en caché local). C++ legacy documentaba ~105 s → **117 s**
  (variación de carga/máquina, mismo GCC 16.2.0). Blood documentaba ~64 s release / 15–25 s dev →
  **38.6 s frío / 33.2 s primera en copia / 4.2–7.9 s incremental / 16.4 s dev** (caché del
  compilador vacía o tibia según fila). El release `--opt z --lto full` de Blood (71.1 s) sigue
  siendo ~2× el build frío por defecto y aun así ~7.4× más rápido que el limpio de Rust.
- **Tamaño del exe de Rust**: el build limpio de hoy da 23,570,432 B (22.48 MiB, SHA-256
  `34269815…`), 43,520 B más que el binario empaquetado en `dist\` (23,526,912 B) porque el árbol
  actual es posterior al empaquetado del 26/12; el tamaño de `target\` para un solo perfil release
  limpio es 1,042.1 MiB, muy lejos de los 77.28 GB del `target\` antiguo con debug+release.
- **Blood**: no tiene un modo `clean` formal; la caché de objetos vive en
  `%LOCALAPPDATA%\blood\cache` (~1.2 GiB) y el flag global `--db DIR` la redirige. Para el "frío" se
  usó un `--db` vacío dentro de `analysis-blood\buildbench\blood-cache-cold` (1,191 objetos nuevos,
  355.5 MiB); la caché real del usuario no se borró. Los builds no dejan archivos en el proyecto
  salvo el `.exe` de salida indicado con `-o`.
- **C++**: los builds en copia reproducen el tamaño exacto de los binarios oficiales
  (2,497,701 B y 4,862,464 B); los SHA-256 difieren porque el binario incrusta rutas de compilación
  distintas. El legacy no tiene incremental por diseño del script (`build.ps1` lanza un único `g++`
  con todos los `.cpp`), así que cada iteración cuesta ~2 min.

## 8. Arquitectura y paridad funcional

### 8.1 Stack

| Aspecto | C++ (Qt 6) | Rust original | Blood |
|---|---|---|---|
| Lenguaje / build | C++20; CMake + Ninja + GCC 16.2 (MSYS2 UCRT64), Qt 6.12.1, `-O3`; build legacy con MinGW + `build.ps1` | Rust 1.101 (edition 2024), Cargo workspace (7 crates), perfil release `lto=fat`, `opt-level=z`, `strip`, `panic=abort`, `--no-default-features` | Blood 0.0.23; `blood build` (Clang 23 + CRT/SDK MSVC portables), dependencias `pkg/*` de Blood (`ui`, `ui.app`, `vt`, `bsqlite`, `ansi`, `fuzzy`, `semver`) |
| UI | Qt 6 Widgets, canvas raster `QWidget` + `QPainter` por defecto; `QOpenGLWidget` + `QPainter` opcional (`--render gl` / `RUSTYTERM_RENDER=gl`) con fallback a raster; UI immediate-mode compartida | **Rune** (UI propia del repo `anomalyco/rune`), CPU-first en release (rasterizador software), GPU opcional en debug; 33 escenas | **`pkg/ui` + `ui.app`** (host nativo Windows: ventana Win32, DirectWrite, D3D12), UI declarativa/reactiva con `Runner<Main, Msg>`, `Msg` + `update` |
| Render / animación | `QPainter`; animaciones de overlay/toast (170/200 ms), repinta solo con cambios (timer 16 ms); GL 4.26 ms/frame vs raster 8.25 ms | Rune (CPU-first); sin cifra de frame | Redibujado por el host `ui.app` (D3D12/DirectWrite); sin animaciones de overlay documentadas |
| Backend vault/cripto | SQLite + libsodium (Argon2id 64 MiB/3/1, XChaCha20-Poly1305), Credential Manager en Windows, compatible con vault Rust | `rustyterm-vault`: rusqlite (bundled), argon2, chacha20poly1305, zeroize, Credential Manager | `pkg/bsqlite` (SQLite propio en Blood) + `std.crypto` (Argon2id, HChaCha20 + ChaCha20-Poly1305 RFC 8439, sealed blobs/AAD); sin `secure_delete`; sin zeroize; keychain sin cablear |
| SSH / SFTP / terminal | libssh2 + OpenSSL (password, clave, agente), SFTP vía libssh2, emulador VT propio; forwarding local `-L` real | `russh` + `russh-sftp` + tokio; `alacritty_terminal`; jump hosts, `-L`, `-D`/`-R` (parcial), updater | **SSH-2 escrito desde cero en Blood** (curve25519-sha256, ssh-ed25519, chacha20-poly1305@openssh.com, password + ed25519 sin cifrar, PTY, resize); **SFTP v3 propio**; **`pkg/vt`** (emulador) con renderer de grid propio; sin forwarding, sin agente, sin claves cifradas/RSA/ECDSA, sin generación de claves en UI |
| Concurrencia | Hilo de I/O por pane SSH, workers; UI Qt en el hilo principal | tokio multihilo; job runner para vault/updater; workers SFTP | **Un solo hilo de UI**; poll de 16 ms solo mientras hay sesión/toast activo (`app.blood:1126`); sin hilos para KDF/SQLite/SSH/SFTP |
| Plataformas | Windows verificado; fuentes y CMake preparados para Linux/macOS (no probados) | Windows primario; CI Linux; macOS best-effort | Solo Windows (host `ui.app` Win32/D3D12/DirectWrite) |
| Empaquetado | `build-qt\rustyterm.exe` + 57 archivos (90.25 MiB) o bundle 1 exe `dist\RustyTerm-0.2.1-x64.exe` (37.61 MiB) | 1 exe único (22.44 MiB) + ZIP + instalador Inno Setup | 1 exe (8.52 MiB) + carpeta `assets\fonts` (1.10 MiB) + `VCRUNTIME140.dll` del sistema; **subsistema CUI (consola)** |
| Herramientas dev | `--scene`, `--snap`, `--shot`, `--bench-frames`, `--list-scenes`, `--render`, `--demo`; 33 escenas; 4 archivos de test | `--scene/--snap/--tree/--script` solo debug; `cargo nextest`; tests por crate | Sin CLI; solo GUI; tests `blood test` (11 bloques) |

### 8.2 Paridad (según README/coverage de cada proyecto y `docs/PARITY.md` de C++)

Leyenda: ✅ sí · ◐ parcial · ❌ no · — no aplica.

| Capacidad | C++ Qt 6 | Rust v0.2.1 | Blood |
|---|---|---|---|
| Onboarding / crear vault / unlock / lock | ✅ | ✅ | ✅ (campos sin enmascarar) |
| Vault SQLite schema v1 + Argon2id + XChaCha20-Poly1305 + AAD | ✅ | ✅ | ✅ (compatibilidad verificada con vault creado por Rust) |
| Hosts, grupos, favoritos, búsqueda, filtros de sidebar | ✅ | ✅ | ✅ (chips All/Favorites/grupos, búsqueda, colapso) |
| Host editor (crear/editar/borrar/grupo inline/favorito/notas) | ✅ | ✅ | ✅ (aprox. visual) |
| Quick connect + password | ✅ | ✅ | ✅ |
| Verificación de host key (TOFU + bloqueo por mismatch) | ✅ (E2E) | ✅ | ✅ (módulo + UI) |
| Terminal PTY real, resize, colores 16/256/RGB, alt screen, scrollback | ✅ (VT propio) | ✅ (alacritty_terminal) | ◐ (`pkg/vt` + renderer propio; sin copy/paste ni selección en UI) |
| SFTP navegar, subir, bajar, mkdir, rename, delete | ✅ (dock + vista completa; transferencias síncronas) | ✅ (dual-pane, drag&drop, progreso, cancelar) | ◐ (vista completa Local/Remote, upload/download reales; sin drag&drop, dock, progreso por trozos, cancelar; sin hilo) |
| Múltiples pestañas / split view / Files dock | ◐ (shell y split planos; rename/context menus no) | ✅ | ❌ (una sola sesión; Files a pantalla completa) |
| Port forwarding `-L` | ✅ | ✅ | ❌ |
| `-D` SOCKS5 / `-R` remoto / cadenas jump-host | ❌ (solo metadatos) | ◐ / ✅ | ❌ |
| SSH key auth (clave privada) y agente | ◐ (código existe; agente no E2E) | ✅ | ❌ (solo ed25519 sin cifrar a nivel módulo; agente "no disponible") |
| Generar/importar claves (Ed25519) | ◐ (genera claves OpenSSH Ed25519 válidas; import y passphrase no) | ✅ | ❌ (listas read-only) |
| Keychain / Windows Credential Manager + auto-lock | ◐ (Credential Manager sí; auto-lock no aplicado en GUI) | ✅ | ❌ (checkbox presente, "wiring pending") |
| Settings persistentes + restore de workspace | ✅ | ✅ | ❌ (fuente y auto-lock solo en memoria; sin restore) |
| Tema claro / sistema | ✅ | ✅ | ❌ (solo oscuro; tokens claro existen) |
| Snippets CRUD / known hosts CRUD / port-forward rules UI | ✅ (snippets, known hosts, forwarding) | ✅ | ◐ (snippets/keys/known-hosts read-only; forwards solo datos) |
| Export cifrado/plano v1 | ✅ | ✅ | ❌ (solo helper de AAD) |
| Import wizard / import OpenSSH config | ◐ (wizard demo; sin aplicar en vivo) / ❌ | ✅ | ❌ |
| Updater GitHub Releases + firma + rollback | ❌ | ✅ | ❌ |
| Atajos globales (Ctrl+K, Ctrl+L, etc.) / command palette | ◐ (Ctrl+K, atajos de terminal; sin F2, etc.) | ✅ | ◐ (overlay de paleta existe; sin atajos salvo Enter en unlock) |
| Copiar/pegar, selección, bracketed paste | ◐ (Ctrl+C visible / Ctrl+V; sin selección con ratón ni confirmación de multi-línea) | ✅ | ❌ (vt soporta parte, UI no expone) |
| Accesibilidad | ✅ Qt + foco/IME | ✅ (árbol Rune) | ◐ (campos/botones etiquetados; canvas decorativos) |
| Hilos/background para KDF/SQLite/SSH/SFTP | ✅ | ✅ | ❌ |
| Seguridad: zeroize de secretos, secure_delete | ✅ (`sodium_memzero`, secure_delete) | ✅ (`zeroize`, secure_delete) | ❌ (`str`/`[u8;32]` sin zeroizado, sin `secure_delete`) |
| Tests | 59 backend + 69 live-flow (x2) + 38 UI raster + 14 UI GL (documentado); 4 archivos en `tests/` | **374** atributos `#[test]`/`#[tokio::test]` en `apps`+`crates` (medido; README dice "200+") | **11** bloques: 7 reales (4 cripto, vault CRUD, compat vault Rust, vt) + 4 de integración que se auto-omiten sin `dev_server` |

Conclusión de paridad: **Rust es la referencia completa**; **C++ Qt cubre casi todo el producto**
(con brechas honestas: import en vivo, jump hosts, `-D`/`-R`, updater, claves cifradas, agente no
E2E, selección de terminal con ratón, rename/context menus de pestañas); **Blood es un vertical
slice**: cubre bien vault/cripto/SSH/SFTP/terminal y la pantalla principal + editor de host + TOFU +
paleta + settings básicos, pero **no cubre** forwarding, jump hosts, import/export, updater,
keychain/auto-lock, persistencia de settings/workspace, tema claro, pestañas múltiples/split/Files
dock, atajos, copy/paste/selección, ni concurrencia; y su UI es aproximada, no pixel-perfect.

## 9. Estado de compilación y pruebas

- **C++**: `build-qt\rustyterm.exe` (2,497,701 B, 20:29:15) y `build\rustyterm.exe` (4,862,464 B,
  17:49:15) arrancan y pintan onboarding/locked/demo; los benchmarks headless funcionan (33 escenas).
  Ambos builds se reprodujeron sin errores en copia aislada (§7.1): Qt limpio 82.9 s / incremental
  10.7 s; legacy 117.1 s (siempre completo). No se re-ejecutaron las suites de test de C++ en esta
  sesión; `BENCHMARKS.md` documenta la última pasada completa (backend 59, live-flow 69/69 en ambos
  builds, UI raster 38/38, GL 14/14).
- **Rust**: **compila sin errores** desde el árbol actual en copia aislada con
  `cargo build --release --locked --no-default-features -p rustyterm` (rustc/cargo 1.101.0,
  `x86_64-pc-windows-gnu`, `--locked`, dependencias ya en la caché local de Cargo): limpio **527.2 s
  (8m47s)** → exe 23,570,432 B; incremental release 256.4 s (`main.rs`) / 227.6 s (`core/lib.rs`);
  sin cambios 2.5 s. El `target\` del proyecto original sigue ausente; el runtime se midió con el
  binario empaquetado de `dist\` (0.2.1, 23,526,912 B), que arranca y funciona en los 3 estados
  medidos. No se ejecutaron los tests de Rust en esta sesión.
- **Blood**: **compila sin errores** desde el código actual en copia aislada con el toolchain de
  `bloodshot\repo\target\win`: release frío 38.6 s (caché vacía), 33.2 s primera vez con caché
  global tibia, incremental semántico 7.5–7.9 s, dev 16.4 s (12.85 s en el proyecto original),
  `--opt z --lto full` 71.1 s. El exe de `target\` (17:30:10) arranca,
  muestra onboarding con datos vacíos, locked con vault Rust y workspace tras desbloquear con
  `change-me-12345` (captura verificada), con CPU idle 0.
- **Tests Blood en esta sesión**: se ejecutaron en una **copia temporal parcheada** del proyecto
  (`analysis-blood\blood-test\`) redirigiendo las rutas absolutas hardcodeadas de los tests
  (`rt-vault-test`, `rt-rust-seed`, `devserver.out`) para no escribir fuera de `analysis-blood\`.
  Resultado: `blood test` → `listed=0 picked=11 executed=11 passed=11 failed=0` en 32.7 s.
  De los 11, **4 son de integración y se auto-omiten** si no existe el banner de `dev_server`
  (no disponible: `dev_server.exe` vivía en el `target\debug\examples\` de Rust, hoy ausente);
  los **7 restantes** (4 vectores/roundtrip cripto, Argon2id, vault CRUD, desbloqueo de vault
  creado por Rust, vt) pasan realmente. El README de Blood reporta 11/11 con `dev_server` activo
  el mismo día.

## 10. Veredicto para decidir

1. **C++ Qt 6 raster (por defecto)** es la opción más equilibrada para el producto real hoy:
   paridad casi completa, rendimiento de pintado holgado (6.1 ms/pintado 1x, snapshot 284 ms),
   50 MiB WS / 50.6 MiB privados, arranque ~0.20–0.23 s, y un exe de 2.38 MiB. Build: 82.9 s
   limpio (app + 2 tests + deploy) y 10.7 s incremental. Su precio es el runtime Qt/ICU de
   90.25 MiB o un bundle de 37.61 MiB con primera extracción lenta.
   GL solo merece la pena si se necesita 2x/GPU y se aceptan 156–159 MiB WS y ~0.5 s de arranque.
2. **C++ legacy GDI+** sigue siendo el campeón de RAM (21.5–22.8 MiB WS, 9.5 MiB privados) y de
   payload pequeño (11.28 MiB), pero es Windows-only, sin animaciones, visualmente menos fluido y
   sin incremental (117.1 s por build); útil como build de comparación o para equipos muy justos de
   memoria.
3. **Rust original v0.2.1** es la referencia funcional y la mejor huella si se quiere un único exe:
   22.44 MiB (22.48 MiB el build limpio de hoy), 42 MiB WS, 17 MiB privados, arranque real
   ~60–75 ms (handle ~30 ms). Su coste es código (105 archivos, 67k líneas no vacías) y tiempo de
   build: 8m47s limpio y 3m47–4m16s incremental release (fat LTO; el incremental rápido ~9 s
   documentado es para dev/test, no para release); su `target\` original ya no está en disco.
4. **Blood**: buena prueba de concepto (vault/crypto/SSH/SFTP/VT propios en 10 archivos, **el build
   más rápido: 38.6 s en frío y 7.5–7.9 s incremental**, exe 8.52 MiB; 6.07 MiB con LTO+z; 7 tests
   reales en verde y compatibilidad de vault demostrada), pero **no está listo para sustituir a C++
   ni a Rust**: 92–98 MiB WS (el peor de los
   tres en RAM, ~2.2× Rust, ~1.9× Qt raster), UI de un solo hilo que bloquea en KDF/SSH/SFTP, sin
   forwarding/jump/import-export/updater/keychain/persistencia/multi-pestaña/copy-paste, sin
   headless para medir rendimiento, fuentes externas con ruta absoluta hardcodeada, subsistema CUI
   (ventana de consola) y README con cifras de binario ya desfasadas. Solo tiene sentido seguir
   invirtiendo si se apuesta estratégicamente por Blood: el siguiente hito mínimo sería hilos +
   paridad de features + reducir el coste del host D3D12 (o render CPU) y empaquetar fuentes.

## 11. Caveats y reproducibilidad

- **Momento de la foto**: 2026-12-27, GUI/RAM 20:25–20:47 y builds 20:50–21:14. El proyecto C++
  estaba siendo editado por otro proceso (fuentes 20:24–20:29; docs 20:30:44). Los conteos de C++
  son de las 20:47 (49 archivos / 18,127 líneas / 844,190 B) y difieren de `BENCHMARKS.md`
  (18,014 / 838,244 B) por esas ediciones; los binarios/hashes medidos están en §2 (el exe Qt
  actual es 2,497,701 B / SHA-256 `31676385…`). Si el árbol C++ cambia de nuevo, las cifras de C++
  deben releerse.
- **Criterio de líneas**: `BENCHMARKS.md` cuenta líneas totales en C++ y no vacías en Rust; en este
  informe se dan ambos criterios para los tres. Los bytes son siempre bytes en disco.
- **Rust: runtime vs build**: el runtime se midió con `dist\rustyterm-0.2.1-windows-x64.exe`
  (23,526,912 B, mismo SHA-256 que el `rustyterm.exe` del ZIP y que `dist\SHA256SUMS.txt`) porque
  `target\` no existía. El build limpio posterior del árbol actual (§7.1) produce 23,570,432 B
  (SHA-256 `34269815…`), 43,520 B más: el árbol (`Cargo.lock` y fuentes con mtime 12/26 22:08) es
  posterior al empaquetado (21:25), así que el binario de `dist` no es byte a byte el del árbol
  actual. Los tests de Rust no se ejecutaron en esta sesión.
- **Tiempos de compilación (caveats)**: cada build se hizo en una copia aislada
  (`analysis-blood\buildbench\`), una sola vez por variante (sin repetir para promediar), con
  `Stopwatch` de pared que incluye arranque de PowerShell/CMake/scripts; la máquina pudo compartir
  CPU con procesos de fondo ajenos (Defender, otros agentes). Cargo usó el registro de crates y el
  checkout git de Rune ya cacheados (sin descargas; una caché fría de Cargo añadiría tiempo de red).
  El build de Rust se lanzó sin otras tareas pesadas propias en paralelo. En Blood, "frío" es con
  `--db` vacío en `analysis-blood\buildbench\blood-cache-cold` (la caché global
  `%LOCALAPPDATA%\blood\cache`, ~1.2 GiB, no se tocó); el LTO+z (71.1 s) y el release/dev de 20.7 /
  12.85 s se midieron antes en el proyecto original con caché tibia. En C++ Qt el build limpio
  incluye los 3 targets y `windeployqt`; el incremental toca `src\app.cpp` con un comentario. En
  legacy no hay incremental por diseño. `rust-src\target` ocupa 1,042.1 MiB tras el build limpio
  release.
- **Geometría ventana Qt**: las corridas fresh de Qt de 20:40–20:42 usaron una ventana de
  1022×634 lógicos (1278×792 px) en lugar de 1280×800 lógicos (1600×1000 px) como el resto; el
  mismo exe había abierto a 1280×800 lógicos minutos antes. Se reportan ambas tandas y la
  comparación principal usa locked/demo (todos a 1280×800 lógicos). Rust mide 1600×1000, Blood
  1600×973 y legacy 1600×1000.
- **Arranque Rust**: `MainWindowHandle != 0` lo captura la ventana auxiliar `Rune Event Target`; se
  añadió la métrica "ventana real visible" (≥600×400) para los tres. Los primeros arranques en
  frío tras copiar/rebuild pudieron incluir escaneo antivirus (pilotos de 235 ms en Blood y 688 ms
  en Rust, descartados en las medianas).
- **Blood no tiene modo headless/demo/CLI**: no hay cifras de pintado, fps, snapshot ni demo
  workspace. El "workspace" de Blood se midió desbloqueando con automatización de teclado sobre el
  vault fixture; el pico de WS (161.5 MiB) incluye el KDF Argon2id (64 MiB). `scripts\snap.ps1`
  solo captura pantalla.
- **Dependencias de Blood**: el exe no embebe las fuentes; `fonts_base()` busca
  `assets\fonts\` relativo al cwd, luego `..\assets\fonts\`, y por último la ruta absoluta
  `C:\Users\edom_\BloodProjects\rustyterm\assets\fonts\`. Las corridas se hicieron con cwd =
  `BloodProjects\rustyterm`. Requiere `VCRUNTIME140.dll` (presente en `System32`, 14.50.35719.0).
  El binario es `IMAGE_SUBSYSTEM_WINDOWS_CUI` (los otros tres son GUI); los lanzamientos se
  hicieron con `CreateNoWindow=true`.
- **Tests Blood**: se ejecutaron en copia parcheada dentro de `analysis-blood\blood-test\`; los 4
  tests de integración SSH/SFTP se auto-omiten porque no hay `dev_server.exe` (Rust `target\`
  eliminado; `%TEMP%\opencode\devserver.out` es un residuo de la sesión anterior y no se tocó).
- **Log de la app C++**: cada arranque GUI de Qt escribe `%TEMP%\rustyterm-ui.log` (comportamiento
  propio de la app). El vault real `%LOCALAPPDATA%\RustyTerm` no se tocó: todas las corridas usaron
  `RUSTYTERM_DATA_DIR` dentro de `analysis-blood\data\`.
- **Evidencia en bruto** (temporal, no versionada):
  `analysis-blood\gui-fresh.json`, `gui-fresh-qt-newbuild.json`, `gui-locked.json`, `gui-demo.json`,
  `gui-rust-demo2.json`, `blood-workspace.json`, `cpp-headless.json`,
  `buildbench\rust-build-times.json`, `buildbench\rust-build-bench.ps1`, `logs\*.log`
  (`rust-*.log`, `cppqt-*.log`, `cpplegacy-*.log`, `bloodbuild-*.log`),
  `shots\blood-workspace-run*.png`, `blood-test\`, `blood-build*\`, `buildbench\{cpp-qt,cpp-legacy,rust-src,blood-src,blood-cache-cold}`.
  No se ejecutó `git init` ni se modificó ningún archivo de los tres proyectos (aparte de este
  informe nuevo).
