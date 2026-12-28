#!/usr/bin/env bash
# Packages the Linux x64 CppTerm release assets from build-linux/cppterm.
#
# Usage:
#   bash scripts/package-linux.sh <version>
#
# Outputs (under dist/):
#   cppterm-<version>-linux-x64          raw cppterm ELF binary
#   CppTerm-<version>-linux-x64.tar.gz   portable bundle:
#     CppTerm-<version>-linux-x64/
#       cppterm.sh                     launcher (LD_LIBRARY_PATH / Qt plugin paths)
#       cppterm                        application binary
#       assets/                        fonts + branding
#       lib/                           bundled shared libraries (Qt 6 + deps)
#       plugins/platforms/             Qt platform plugins (xcb + offscreen)
#       README.txt
#
# Shared-library policy: every non-host library reported by `ldd` for the
# binary and for the bundled platform plugins is copied (resolved through
# `readlink -f`) into lib/. Excluded are glibc/core/loader pieces and
# GPU/system-driver libraries that must come from the host: linux-vdso,
# ld-linux, libc, libm, libpthread, libdl, librt, libresolv, libutil, libanl,
# libnsl, libthread_db, libBrokenLocale, libnss_*, libGL*, libEGL*,
# libOpenGL*, libdrm*, libgbm*. Missing (`not found`) dependencies are
# reported as warnings, not treated as fatal.
#
# Requirements: bash, coreutils, findutils, tar, gzip, glibc ldd.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

if [ "$#" -ne 1 ] || [ -z "${1:-}" ]; then
  echo "Usage: bash scripts/package-linux.sh <version>" >&2
  exit 2
fi
VERSION="$1"
if ! printf '%s' "$VERSION" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$'; then
  echo "package-linux: invalid version '$VERSION' (expected MAJOR.MINOR.PATCH[-prerelease])" >&2
  exit 2
fi

fail() {
  echo "package-linux: ERROR: $*" >&2
  exit 1
}

cd "$REPO_ROOT"

BINARY="$REPO_ROOT/build-linux/cppterm"
ASSETS_DIR="$REPO_ROOT/assets"
DIST_DIR="$REPO_ROOT/dist"
BUNDLE_NAME="CppTerm-${VERSION}-linux-x64"
RAW_ASSET="$DIST_DIR/cppterm-${VERSION}-linux-x64"
TARBALL="$DIST_DIR/${BUNDLE_NAME}.tar.gz"

[ -f "$BINARY" ] || fail "missing build artifact: $BINARY (run cmake --build build-linux first)"
[ -x "$BINARY" ] || fail "build artifact is not executable: $BINARY"
[ -d "$ASSETS_DIR" ] || fail "missing assets directory: $ASSETS_DIR"
[ -f "$ASSETS_DIR/fonts/Montserrat-Bold.ttf" ] || fail "missing required font asset: $ASSETS_DIR/fonts/Montserrat-Bold.ttf"

for tool in ldd readlink tar gzip find basename dirname mktemp; do
  command -v "$tool" >/dev/null 2>&1 || fail "required tool not found on PATH: $tool"
done

# True (0) for libraries that must come from the host and are never bundled:
# glibc/core/loader pieces and GPU/system-driver libraries.
is_host_library() {
  case "$1" in
    linux-vdso*|ld-linux*|ld-musl*|libc.so*|libm.so*|libpthread*|libdl.so*|librt.so*|\
    libresolv*|libutil*|libanl*|libnsl*|libthread_db*|libBrokenLocale*|libnss_*|\
    libGL*|libEGL*|libOpenGL*|libdrm*|libgbm*)
      return 0
      ;;
    *)
      return 1
      ;;
  esac
}

trim() {
  local s="$1"
  s="${s#"${s%%[![:space:]]*}"}"
  s="${s%"${s##*[![:space:]]}"}"
  printf '%s' "$s"
}

declare -A BUNDLED_LIBS=()
declare -a MISSING_DEPS=()
STAGE_DIR=""

# Copy one library (resolved through readlink -f) into lib/ unless it is a host
# library or already bundled. The destination keeps the soname basename from
# ldd so the dynamic loader finds it at runtime.
add_library() {
  local raw="$1" origin="$2"
  raw="$(trim "$raw")"
  [ -n "$raw" ] || return 0
  local base
  base="$(basename -- "$raw")"
  if is_host_library "$base"; then
    return 0
  fi
  case "$raw" in
    /*) ;;
    *)
      # e.g. linux-vdso.so.1 without a path; not a regular file on disk.
      return 0
      ;;
  esac
  if [ -n "${BUNDLED_LIBS[$base]:-}" ]; then
    return 0
  fi
  local resolved
  if ! resolved="$(readlink -f -- "$raw" 2>/dev/null)" || [ -z "$resolved" ] || [ ! -f "$resolved" ]; then
    echo "package-linux: warning: could not resolve library '$raw' (needed by $origin); not bundled" >&2
    MISSING_DEPS+=("$origin -> $raw (unresolvable)")
    return 0
  fi
  cp -L -- "$resolved" "$STAGE_DIR/lib/$base"
  BUNDLED_LIBS["$base"]="$resolved"
}

# Parse `ldd` output for one ELF file and copy its transitive dependencies.
# `not found` entries are reported but never fatal.
collect_ldd_deps() {
  local target="$1" ldd_out line raw
  ldd_out="$(LC_ALL=C ldd -- "$target" 2>&1)" || true
  case "$ldd_out" in
    *"not a dynamic executable"*|*"not a regular file"*|*"No such file or directory"*)
      fail "ldd could not analyze $target: $(printf '%s\n' "$ldd_out" | head -n 1)"
      ;;
  esac
  while IFS= read -r line; do
    [ -n "$line" ] || continue
    case "$line" in
      *"=> not found"*)
        raw="${line%%=>*}"
        raw="$(trim "$raw")"
        if ! is_host_library "$(basename -- "$raw")"; then
          echo "package-linux: warning: dependency '$raw' not found for $target (not bundled; not present on this host)" >&2
          MISSING_DEPS+=("$target -> $raw (not found)")
        fi
        ;;
      *"=> "*)
        raw="${line#*=> }"
        raw="${raw%% (*}"
        add_library "$raw" "$target"
        ;;
      *"("*)
        raw="${line%% (*}"
        add_library "$raw" "$target"
        ;;
      *)
        echo "package-linux: warning: unrecognized ldd output line for $target: $line" >&2
        ;;
    esac
  done <<< "$ldd_out"
}

# Locate a Qt 6 platform plugin under /usr/lib* (Debian multiarch, /usr/lib64,
# /usr/lib). Prints the first match and returns 0, or returns 1.
find_qt_plugin() {
  local filename="$1" base found
  for base in /usr/lib/x86_64-linux-gnu /usr/lib64 /usr/lib; do
    [ -d "$base" ] || continue
    found="$(find "$base" -type f -path "*/qt6/plugins/platforms/$filename" 2>/dev/null | LC_ALL=C sort | head -n 1 || true)"
    if [ -n "$found" ]; then
      printf '%s\n' "$found"
      return 0
    fi
  done
  return 1
}

print_plugin_diagnostics() {
  echo "--- Qt 6 platform plugin files under /usr/lib*:" >&2
  find /usr/lib /usr/lib64 -type f -path '*/qt6/plugins/platforms/*' 2>/dev/null | LC_ALL=C sort >&2 || true
  echo "--- dpkg -L qt6-qpa-plugins:" >&2
  dpkg -L qt6-qpa-plugins 2>/dev/null >&2 || true
  echo "--- installed qt6 packages (dpkg -l 'qt6*'):" >&2
  dpkg -l 'qt6*' 2>/dev/null >&2 || true
}

QXCB_PLUGIN="$(find_qt_plugin libqxcb.so || true)"
if [ -z "$QXCB_PLUGIN" ]; then
  echo "package-linux: ERROR: Qt 6 xcb platform plugin (libqxcb.so) not found under /usr/lib*/qt6/plugins/platforms" >&2
  print_plugin_diagnostics
  fail "Qt 6 xcb platform plugin missing (install qt6-qpa-plugins)"
fi

# Upstream Qt ships the offscreen plugin as libqoffscreen.so; accept
# liboffscreen.so as well in case a distribution renames it.
OFFSCREEN_PLUGIN="$(find_qt_plugin libqoffscreen.so || true)"
if [ -z "$OFFSCREEN_PLUGIN" ]; then
  OFFSCREEN_PLUGIN="$(find_qt_plugin liboffscreen.so || true)"
fi
if [ -z "$OFFSCREEN_PLUGIN" ]; then
  echo "package-linux: ERROR: Qt 6 offscreen platform plugin (libqoffscreen.so / liboffscreen.so) not found under /usr/lib*/qt6/plugins/platforms" >&2
  print_plugin_diagnostics
  fail "Qt 6 offscreen platform plugin missing (install qt6-qpa-plugins)"
fi

echo "Binary:          $BINARY"
echo "xcb plugin:      $QXCB_PLUGIN"
echo "offscreen plugin: $OFFSCREEN_PLUGIN"

STAGE_ROOT="$(mktemp -d "${TMPDIR:-/tmp}/cppterm-package-linux.XXXXXX")"
cleanup() {
  rm -rf -- "$STAGE_ROOT"
}
trap cleanup EXIT

STAGE_DIR="$STAGE_ROOT/$BUNDLE_NAME"
mkdir -p "$STAGE_DIR/lib" "$STAGE_DIR/plugins/platforms" "$DIST_DIR"

cp -L -- "$BINARY" "$STAGE_DIR/cppterm"
chmod 0755 -- "$STAGE_DIR/cppterm"
cp -R -- "$ASSETS_DIR" "$STAGE_DIR/assets"

cp -L -- "$QXCB_PLUGIN" "$STAGE_DIR/plugins/platforms/libqxcb.so"
chmod 0755 -- "$STAGE_DIR/plugins/platforms/libqxcb.so"
# Normalized bundle name per the Linux asset contract. Qt discovers platform
# plugins by their embedded metadata, so the file name does not need to match
# the upstream libqoffscreen.so name.
cp -L -- "$OFFSCREEN_PLUGIN" "$STAGE_DIR/plugins/platforms/liboffscreen.so"
chmod 0755 -- "$STAGE_DIR/plugins/platforms/liboffscreen.so"

cat > "$STAGE_DIR/cppterm.sh" <<'EOF'
#!/usr/bin/env bash
# CppTerm portable launcher: run the bundled binary with the bundled Qt
# libraries, plugins and assets; excluded system/GPU libraries come from the host.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export LD_LIBRARY_PATH="$HERE/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$HERE/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="$HERE/plugins/platforms"
exec "$HERE/cppterm" "$@"
EOF
chmod 0755 -- "$STAGE_DIR/cppterm.sh"

cat > "$STAGE_DIR/README.txt" <<EOF
CppTerm ${VERSION} - portable Linux x64 bundle
================================================

Run:
  ./cppterm.sh [options]

Examples:
  ./cppterm.sh                        start the desktop UI
  ./cppterm.sh --render gl            use the GPU (OpenGL) canvas
  ./cppterm.sh --list-scenes          list the demo scenes
  ./cppterm.sh --help                 command-line options

Layout:
  cppterm.sh              launcher; sets LD_LIBRARY_PATH, QT_PLUGIN_PATH and
                          QT_QPA_PLATFORM_PLUGIN_PATH, then runs cppterm
  cppterm                 CppTerm executable
  assets/                 bundled fonts and branding
  lib/                    bundled shared libraries (Qt 6 and dependencies)
  plugins/platforms/      Qt platform plugins (libqxcb.so for X11/XWayland,
                          liboffscreen.so for headless/snapshot runs)

System requirements:
  - Linux x64 desktop (glibc-based distribution, built on Ubuntu 24.04)
  - X11 desktop or Wayland session with XWayland (the xcb platform plugin is
    used for the windowed UI)
  - Host OpenGL driver (Mesa/libglvnd) for --render gl; a GPU is optional.
    The default raster renderer needs no GPU and --render gl falls back to
    raster when OpenGL is unavailable.
  - Host font configuration (/etc/fonts) for font fallback; the Montserrat
    UI fonts are loaded from the bundled assets/fonts directory.

Notes:
  - Keep cppterm.sh, cppterm, assets/, lib/ and plugins/ together.
  - The raw cppterm-${VERSION}-linux-x64 release asset is the same binary
    without the bundled libraries (for packagers); prefer this tarball for
    manual runs.
EOF
chmod 0644 -- "$STAGE_DIR/README.txt"

# Collect the transitive shared libraries of the binary and of both platform
# plugins (the xcb plugin pulls in Qt6XcbQpa, xcb-*, xkbcommon, dbus, ...).
collect_ldd_deps "$BINARY"
collect_ldd_deps "$QXCB_PLUGIN"
collect_ldd_deps "$OFFSCREEN_PLUGIN"

if [ "${#BUNDLED_LIBS[@]}" -eq 0 ]; then
  fail "no shared libraries were bundled into lib/ (ldd found nothing for $BINARY)"
fi

# Sanity-check the staged bundle before archiving it.
for required in \
  "$STAGE_DIR/cppterm" \
  "$STAGE_DIR/cppterm.sh" \
  "$STAGE_DIR/assets/fonts/Montserrat-Bold.ttf" \
  "$STAGE_DIR/plugins/platforms/libqxcb.so" \
  "$STAGE_DIR/plugins/platforms/liboffscreen.so" \
  "$STAGE_DIR/README.txt"; do
  [ -f "$required" ] || fail "staged bundle is missing $required"
done

rm -f -- "$RAW_ASSET" "$TARBALL"

# Raw binary asset (same ELF executable, without bundled libraries).
cp -L -- "$BINARY" "$RAW_ASSET"
chmod 0755 -- "$RAW_ASSET"

# Portable bundle with a single top-level directory.
tar --sort=name --owner=0 --group=0 --numeric-owner -czf "$TARBALL" -C "$STAGE_ROOT" "$BUNDLE_NAME"

[ -s "$RAW_ASSET" ] || fail "raw asset missing or empty: $RAW_ASSET"
[ -s "$TARBALL" ] || fail "tarball missing or empty: $TARBALL"

if [ "${#MISSING_DEPS[@]}" -gt 0 ]; then
  echo "package-linux: ${#MISSING_DEPS[@]} dependency warning(s) (reported, not fatal):" >&2
  printf '  %s\n' "${MISSING_DEPS[@]}" >&2
fi

echo "Bundled ${#BUNDLED_LIBS[@]} shared libraries into lib/."
echo "Packaged Linux release assets:"
ls -l -- "$RAW_ASSET" "$TARBALL"
