#!/usr/bin/env bash
# Packages the macOS CppTerm release asset from build-macos/cppterm.app.
#
# Usage:
#   bash scripts/package-macos.sh <version>
#
# Output (under dist/):
#   CppTerm-<version>-macos-<arch>.zip   zipped cppterm.app, ad-hoc signed
#                                        (<arch> is arm64 or x64 from uname -m)
#
# Steps: deploy Qt frameworks/plugins into the app with Homebrew's macdeployqt,
# ad-hoc sign the bundle, verify the signature, then zip it with ditto.
# There is no Developer ID signature and no notarization.
#
# Requirements: macOS with Xcode command line tools (codesign, ditto, lipo,
# file, unzip), Homebrew and its Qt 6 formula (macdeployqt). macOS-only script.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

if [ "$#" -ne 1 ] || [ -z "${1:-}" ]; then
  echo "Usage: bash scripts/package-macos.sh <version>" >&2
  exit 2
fi
VERSION="$1"
if ! printf '%s' "$VERSION" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$'; then
  echo "package-macos: invalid version '$VERSION' (expected MAJOR.MINOR.PATCH[-prerelease])" >&2
  exit 2
fi

fail() {
  echo "package-macos: ERROR: $*" >&2
  exit 1
}

if [ "$(uname -s)" != "Darwin" ]; then
  fail "this script must run on macOS (uname -s is $(uname -s))"
fi

cd "$REPO_ROOT"

APP="$REPO_ROOT/build-macos/cppterm.app"
EXE="$APP/Contents/MacOS/cppterm"
DIST_DIR="$REPO_ROOT/dist"

[ -d "$APP" ] || fail "missing app bundle: $APP (run cmake --build build-macos first)"
[ -x "$EXE" ] || fail "missing app executable: $EXE"

for tool in codesign ditto lipo file unzip brew; do
  command -v "$tool" >/dev/null 2>&1 || fail "required tool not found on PATH: $tool"
done

case "$(uname -m)" in
  arm64) ARCH="arm64" ;;
  x86_64) ARCH="x64" ;;
  *) fail "unsupported macOS architecture: $(uname -m) (expected arm64 or x86_64)" ;;
esac

if ! QT_PREFIX="$(brew --prefix qt 2>/dev/null)" || [ -z "$QT_PREFIX" ] || [ ! -d "$QT_PREFIX" ]; then
  fail "Homebrew qt is not installed (brew --prefix qt failed); run: brew install qt"
fi

MACDEPLOYQT=""
for candidate in "$QT_PREFIX/bin/macdeployqt" "$QT_PREFIX/bin/macdeployqt6"; do
  if [ -x "$candidate" ]; then
    MACDEPLOYQT="$candidate"
    break
  fi
done
if [ -z "$MACDEPLOYQT" ]; then
  for candidate in macdeployqt6 macdeployqt; do
    if command -v "$candidate" >/dev/null 2>&1; then
      MACDEPLOYQT="$(command -v "$candidate")"
      break
    fi
  done
fi
[ -n "$MACDEPLOYQT" ] || fail "macdeployqt not found under $QT_PREFIX/bin or on PATH (is Homebrew qt installed?)"

echo "Version:     $VERSION"
echo "Arch:        $ARCH ($(uname -m))"
echo "Qt prefix:   $QT_PREFIX"
echo "macdeployqt: $MACDEPLOYQT"
echo "Binary info before deployment:"
lipo -archs "$EXE" || true
file "$EXE" || true

# Bundle Qt frameworks and plugins into cppterm.app and rewrite install names
# so the app references @executable_path/@loader_path instead of Homebrew.
"$MACDEPLOYQT" "$APP" -always-overwrite || fail "macdeployqt failed for $APP"

# Ad-hoc code signature only (no Developer ID, no notarization). --deep signs
# the nested frameworks and plugins macdeployqt just added.
echo "Ad-hoc signing $APP..."
codesign --force --deep --sign - "$APP" || fail "codesign --force --deep --sign - failed for $APP"
codesign --verify --deep --strict --verbose=2 "$APP" || fail "codesign --verify --deep --strict failed for $APP"

echo "Binary info after deployment:"
lipo -archs "$EXE" || true
file "$EXE" || true
echo "Executable dependencies after deployment:"
otool -L "$EXE" || true
echo "Embedded frameworks:"
ls -1 "$APP/Contents/Frameworks" 2>/dev/null || true
echo "Embedded plugins:"
find "$APP/Contents/PlugIns" -maxdepth 2 -type f 2>/dev/null | LC_ALL=C sort || true

mkdir -p "$DIST_DIR"
ZIP="$DIST_DIR/CppTerm-${VERSION}-macos-${ARCH}.zip"
rm -f -- "$ZIP"
# --keepParent keeps cppterm.app as the single top-level entry in the archive.
ditto -c -k --keepParent "$APP" "$ZIP" || fail "ditto failed to create $ZIP"
[ -s "$ZIP" ] || fail "zip archive missing or empty: $ZIP"
unzip -t "$ZIP" >/dev/null || fail "zip archive failed integrity test: $ZIP"

echo "Packaged macOS release asset:"
ls -l "$ZIP"
