#!/usr/bin/env bash
# Checks that a built StoryBack.app can be loaded with the libraries of another
# SDK sysroot (for example SDK-B288 for the Verse and Verse Pro, while the app
# is built with SDK-B300): every NEEDED library must exist there, and every
# undefined dynamic symbol, with its symbol version, must be defined by one of
# them. It reads the files only (readelf/nm); nothing from the SDK is executed.
#
# Usage: bash tools/check-abi.sh <sysroot> [app]
#   <sysroot>  .../usr/arm-obreey-linux-gnueabi/sysroot of the SDK to check
#   [app]      default: build/StoryBack.app
set -u
SYSROOT="${1:?usage: check-abi.sh <sysroot> [app]}"
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP="${2:-$ROOT_DIR/build/StoryBack.app}"
LIBDIRS="$SYSROOT/lib $SYSROOT/usr/lib $SYSROOT/usr/local/lib"
fail=0

# soname -> real file (follows the soname link, or soname.* when an extractor
# dropped the links, or any library whose SONAME matches)
find_lib() {
  local so="$1" d f
  for d in $LIBDIRS; do
    for f in "$d/$so" "$d/$so".*; do
      [ -e "$f" ] || continue
      f=$(readlink -f "$f")
      [ -f "$f" ] && { echo "$f"; return 0; }
    done
  done
  for d in $LIBDIRS; do
    for f in "$d"/*.so*; do
      [ -f "$f" ] || continue
      readelf -d "$f" 2>/dev/null | grep -q "Library soname: \[$so\]" && { readlink -f "$f"; return 0; }
    done
  done
  return 1
}

[ -f "$APP" ] || { echo "[check-abi] ERROR: $APP not found (run tools/build.sh first)"; exit 1; }
defs=$(mktemp)
trap 'rm -f "$defs"' EXIT

echo "[check-abi] NEEDED libraries"
for so in $(readelf -d "$APP" | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p'); do
  if f=$(find_lib "$so"); then
    echo "  ok       $so -> ${f#"$SYSROOT"}"
    # name@VERSION and the bare name (for unversioned references)
    nm -D --defined-only "$f" 2>/dev/null | awk '{print $NF}' | sed 's/@@/@/' >> "$defs"
    nm -D --defined-only "$f" 2>/dev/null | awk '{print $NF}' | sed 's/@.*//' >> "$defs"
  else
    echo "  MISSING  $so"
    fail=1
  fi
done
sort -u -o "$defs" "$defs"

echo "[check-abi] Undefined symbols"
total=0
missing=0
while read -r sym; do
  total=$((total + 1))
  if ! grep -qxF "$sym" "$defs"; then
    echo "  MISSING  $sym"
    missing=$((missing + 1))
    fail=1
  fi
done < <(nm -D --undefined-only "$APP" | awk '{print $NF}' |
         grep -v -e '^__gmon_start__$' -e '^_ITM_' -e '^__cxa_finalize' -e '^_Jv_RegisterClasses$')
echo "  $total checked, $missing missing"

need=$(readelf -V "$APP" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
if libc=$(find_lib libc.so.6); then
  have=$(readelf -V "$libc" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
  echo "[check-abi] glibc: app needs up to $need, $(basename "$libc") provides up to $have"
fi
if readelf -A "$(find_lib libinkview.so || echo /dev/null)" 2>/dev/null | grep -q 'Tag_ABI_VFP_args: VFP registers'; then
  echo "[check-abi] WARNING: the sysroot's libinkview uses the hard-float convention; the app is softfp"
  fail=1
fi

if [ "$fail" -eq 0 ]; then echo "[check-abi] OK"; else echo "[check-abi] PROBLEMS"; exit 1; fi
