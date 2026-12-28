# Auto-updates and releases

CppTerm updates itself from signed **GitHub Releases** of
[`systemEDOM/cppterm`](https://github.com/systemEDOM/cppterm). The updater is
implemented in `src/core/updater.{h,cpp}` (UI-agnostic, QtCore + libsodium only);
the UI and worker orchestration live in `src/app/live.cpp` and
`src/ui/settings.cpp`.

## Release contract

| Item | Value |
|---|---|
| Repository | `systemEDOM/cppterm` (public) |
| Latest release API | `https://api.github.com/repos/systemEDOM/cppterm/releases/latest` (`Accept: application/vnd.github+json`, capped at 2 MiB) |
| Windows x64 updater payload | `cppterm-<version>-windows-x64-updater-payload.bin` (raw `cppterm.exe` bytes built by CMake; used by the in-app updater; not standalone and not published with an `.exe` extension) |
| Windows single-file download | `CppTerm-<version>-x64.exe` (LZMA2 launcher bundle containing the runtime) |
| Linux x64 | `cppterm-<version>-linux-x64` (raw binary) and `CppTerm-<version>-linux-x64.tar.gz` (portable bundle with `cppterm.sh`, `assets/`, bundled non-system libs and Qt platform plugins) |
| macOS | `CppTerm-<version>-macos-<arch>.zip` (`CppTerm.app` bundle deployed with `macdeployqt`, ad-hoc signed; arch is `arm64` or `x64`) |
| Checksums | `SHA256SUMS.txt`: LF lines of `<64 lowercase hex>  <filename>` |
| Signature | `SHA256SUMS.txt.sig`: **64 raw Ed25519 bytes** over the exact `SHA256SUMS.txt` bytes (no hex, no envelope) |
| Embedded release public key | `bfda515664c1443750caae85f7b05f06b69bb729e79b8bc56bcfb5474457c1ae` (`kReleaseSigningPubkeyHex` in `src/core/updater.cpp`) |
| Signer | `scripts/sign-release.mjs` (Node crypto, reads the public key from `updater.cpp`, cross-checks JWK `x`, never accepts a key override) |

Only stable release tags (`vMAJOR.MINOR.PATCH`) are update candidates; drafts and
prereleases are ignored by the GitHub "latest" endpoint and by the updater. The
payload is downloaded through the hardened system `curl` transport
(`%SystemRoot%\System32\curl.exe` on Windows; `/usr/bin/curl` elsewhere): no shell,
`-q`, HTTPS-only plus HTTPS redirects, host allow-list, URL validation, timeouts,
redirect limit, size caps, and no credentials or identifiers. `curl` exit 63 maps to
`TooLarge`, and exit 22 with `returned error: 403/429` maps to `RateLimited`.

### Verification order

1. Fetch `SHA256SUMS.txt` (cap 256 KiB) and `SHA256SUMS.txt.sig` (exactly 64 bytes).
2. Verify the Ed25519 signature over the exact checksum bytes with the embedded key
   **before** parsing the manifest or fetching the payload.
3. Require a checksum entry for the exact payload asset name.
4. Download the payload (cap 256 MiB, 600 s timeout, low-speed guard), check its
   size against the release metadata when provided, and compare its SHA-256 in
   constant time.
5. Any verification/checksum failure installs nothing and shows a danger toast in
   the GUI.

### Staging, apply and rollback

- `ensureWritable(<exe>)` probes the install directory before downloading; read-only
  locations become "download from GitHub" instead of an elevation attempt.
- The verified payload is staged next to the running executable as
  `<exe>.new` with `<exe>.new.meta` (`{"version":"X.Y.Z","sha256":"..."}`);
  staging writes `.new.meta.part`/`.new.part` with create-new semantics and renames
  them into place. `.new` is never executed directly.
- On explicit **Restart now** or at the next interactive launch, `applyStaged`
  re-verifies `.new` against `.meta`, renames the running executable to `<exe>.old`
  and `.new` into place (rename retries 50/150/400 ms), and relaunches with the
  original arguments and working directory. If the relaunch fails, the swap is
  rolled back; `.old`/`.broken` copies are preserved for recovery and described in
  the error.
- After an applied update, the app records `pending_version`/`pending_launches`.
  If the new version does not reach a successful vault unlock after two further
  starts (third start), the previous `<exe>.old` is restored, the new binary is
  moved to `<exe>.broken`, `failed_version` is recorded, and the restored process
  relaunches. A failed version is skipped by automatic startup apply until an
  explicit **Restart now** (or a newer staged version).
- `confirmHealthy` runs after a successful create/unlock: only when the running
  version matches `pending_version` does it delete `<exe>.old`, clean stale files and
  clear the pending/failed markers.
- Staged files are written directly (no Mark-of-the-Web `Zone.Identifier` stream).

### Persistent state and throttle

`updater-state.json` in the CppTerm data directory (`%LOCALAPPDATA%\CppTerm` on
Windows; `$CPPTERM_DATA_DIR` when set):

```json
{
  "last_checked_unix": 1700000000,
  "staged_version": "0.2.2",
  "failed_version": null,
  "applied_version": "0.2.1",
  "pending_version": null,
  "pending_launches": 0
}
```

Missing, unreadable, oversized (>64 KiB) or corrupt state loads as defaults; writes
go through `<path>.tmp` and rename. Automatic checks run only after the vault is
unlocked, at most once every 24 hours (`last_checked_unix`), when
`check_updates_on_startup` is enabled. Manual checks ignore the throttle. A
completed API response (`Ok`, `InvalidRelease`, `AssetNotFound`, `InvalidUrl`,
`TooLarge`) records the timestamp; transport/offline/rate-limit errors do not.

## App behaviour

- **Settings → Updates** (live mode only): current version, status card, primary
  action, release-notes preview, "Check for updates on startup" and "Download updates
  automatically" toggles (persisted immediately in `app.settings.v1`).
- **After unlock**, when `check_updates_on_startup` is on and no newer check is
  cached, a worker thread performs the throttled check. If a newer release exists
  and `auto_download_updates` is on, it downloads/verifies/stages automatically and
  reports **Ready**; with auto-download off it stops at **Available** with a
  **Download** button.
- **Workspace strip** when an update is staged: `Update vX.Y.Z ready`,
  `Release notes`, `Later`, `Restart now`. `Restart now` is disabled while a
  transfer or updater operation is running; with active SSH sessions it opens a
  confirmation dialog showing how many sessions will close. Restarting auto-locks
  the vault (keeping the Windows device-unlock credential), swaps the executable,
  relaunches, and exits the old process. `Later` only hides the strip for this
  session; the staged update still applies at the next launch.
- **Manual download fallback**: read-only install directories and unsupported
  platforms show "Download from GitHub" and open the validated release page.
- Demo, headless scene/snapshot, benchmark and test launches never touch the
  updater; `CPPTERM_NO_UPDATER=1` disables the network flow for a live launch.
- Self-update currently supports **Windows x64**. Linux and macOS builds are published as
  manual downloads (the in-app updater shows the manual-download path on those platforms).

The raw updater payload (`cppterm-<version>-windows-x64-updater-payload.bin`)
replaces the extracted runtime's `cppterm.exe` (inside
`%LOCALAPPDATA%\CppTerm\runtime\<bundle-id>\` when running from the single-file
bundle, or directly in a portable folder). It is stored as `.bin` so the only
Windows `.exe` asset is the manual-download single-file bundle, and it is not
standalone: it needs the extracted Qt DLLs and assets next to it. The outer
single-file launcher is not modified; new users should download the latest
single-file bundle (`CppTerm-<version>-x64.exe`), while existing installs update
their runtime in place.

**Updating from <= 0.2.2:** those auto-updaters looked for
`cppterm-<version>-windows-x64.exe`; download `CppTerm-<version>-x64.exe` manually
once. Releases from 0.2.3 onward publish the payload as `.bin` and expect it in
that form.

### Prebuilt Linux and macOS assets

- **Linux x64:** download `CppTerm-<version>-linux-x64.tar.gz`, extract it and run
  `./CppTerm-<version>-linux-x64/cppterm.sh` (or run the raw `cppterm-<version>-linux-x64`
  if Qt 6 and the required libraries are installed system-wide). The tarball bundles the
  non-system shared libraries and Qt `platforms` plugins (`xcb`, `offscreen`) and loads them
  through `cppterm.sh`; it still uses the host glibc, X11/XWayland and OpenGL driver.
- **macOS:** download `CppTerm-<version>-macos-<arch>.zip`, unzip it and open `CppTerm.app`.
  The app is deployed with `macdeployqt` and ad-hoc signed (no Apple notarization); on first
  launch use Finder's Open (or `xattr -dr com.apple.quarantine CppTerm.app` if Gatekeeper
  blocks a downloaded copy). Only the runner's native architecture is built per release
  (`arm64` on `macos-latest` in 2026; the asset name carries the architecture).
- All platform assets are listed in `SHA256SUMS.txt` and covered by the Ed25519
  `SHA256SUMS.txt.sig` signature.

## Releasing a new version

The release workflow is `.github/workflows/release.yml`.

1. **Repository secret (one-time):** create the repository secret
   `UPDATE_SIGNING_KEY` on `systemEDOM/cppterm` containing the offline Ed25519
   release seed as unpadded base64url (43 characters, 32 bytes). The seed must
   derive the embedded public key above; `scripts/sign-release.mjs` verifies this
   and refuses any other key. Keep the offline key outside the repository. No
   protected-environment manual gate is configured, so tag pushes publish
   automatically; only people with repository write access should be able to push
   tags.
2. Bump `project(cppterm VERSION X.Y.Z ...)` in `CMakeLists.txt`, commit, and push
   `main`.
3. Tag and push:

   ```bash
   git tag vX.Y.Z
   git push origin vX.Y.Z
   ```

4. The workflow:
   - validates the tag (`vMAJOR.MINOR.PATCH` or prerelease) against
     `CMakeLists.txt` and requires the tagged commit to be on `main`;
   - builds `windows-latest` (MSYS2 UCRT64): all Qt targets, `core_test.exe`, single-file
     bundle (`scripts/pack_single_exe.ps1 -Version <version>`) and raw updater payload
     (`cppterm-<version>-windows-x64-updater-payload.bin`);
   - builds `ubuntu-latest`: `core_test`, raw Linux binary and portable `tar.gz`
     (`scripts/package-linux.sh`), then smoke-tests the bundled app with an offscreen
     snapshot;
   - builds `macos-latest`: `core_test`, `CppTerm.app` via `macdeployqt`, ad-hoc codesign
     and zip (`scripts/package-macos.sh`);
   - generates `SHA256SUMS.txt` over every asset (Windows, Linux, macOS) and signs it;
   - signs `SHA256SUMS.txt` with `scripts/sign-release.mjs` into
     `SHA256SUMS.txt.sig`, checks the signature is 64 bytes and verifies the manifest
     with `sha256sum -c`;
   - creates a **draft** GitHub Release, attaches all assets, then publishes it
     (`--latest` for stable tags; `--prerelease --latest=false` for prerelease tags).

`workflow_dispatch` runs only the validation and all three platform build/artifact steps
on a branch and never publishes a release. If a run leaves a draft behind, delete the draft (or
publish it after verifying) and re-run; never move or re-tag a published release
— bump the version instead.

### Re-signing / verification locally

```powershell
# Build + single-file bundle (version defaults to CMakeLists.txt)
.\scripts\build-qt.ps1
.\scripts\pack_single_exe.ps1 -Version 0.2.2

# Sign a manifest (seed comes from the offline key; never commit or print it)
$env:UPDATE_SIGNING_KEY = '<43-char unpadded base64url Ed25519 seed>'
node scripts/sign-release.mjs dist\SHA256SUMS.txt dist\SHA256SUMS.txt.sig
Remove-Item Env:\UPDATE_SIGNING_KEY
```

Key rotation requires embedding the new public key in `src/core/updater.cpp`, updating
the hardcoded JWK `x` in `scripts/sign-release.mjs`, and replacing the
`UPDATE_SIGNING_KEY` secret; existing installs only trust the old embedded key until
they are updated with a build that embeds the new one.

## Tests

- `tests/core_test.cpp` covers version/tag parsing and ordering, URL allow-lists,
  curl argument vector, text sanitization, checksum parsing, release metadata
  selection (draft/prerelease/same version/missing assets), Ed25519 signature and
  SHA-256 verification against a synthetic key, updater state/throttle/corruption,
  staging, atomic apply, tamper rejection, pending-launch rollback, failed-version
  loop guard, confirm-healthy cleanup and rename retry/rollback seams.
- `tests/live_flow_test.cpp` exercises the Settings → Updates toggles and their
  persistence; headless/demo tests keep the updater offline.
- All tests use in-memory transports and temporary files; no test spawns `curl`
  or touches the network.
