#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDK_DIR="${POCKETBOOK_SDK_DIR:-${HOME}/.local/opt/pocketbook-sdk-b300-6.8}"
TOOLCHAIN_FILE="$SDK_DIR/share/cmake/arm_conf.cmake"
BUILD_DIR="$ROOT_DIR/build/cmake-b300-6.8"
OUTPUT_DIR="$ROOT_DIR/build"
APP_FILE="$OUTPUT_DIR/StoryBack.app"

if [[ "$(uname -s)" != "Linux" ]]; then
  echo "[build] ERROR: run this script in Linux or WSL2, not Git Bash."
  exit 1
fi

for dep in cmake make readelf; do
  if ! command -v "$dep" >/dev/null 2>&1; then
    echo "[build] ERROR: missing required dependency: $dep"
    exit 1
  fi
done

if [[ ! -f "$TOOLCHAIN_FILE" ]]; then
  echo "[build] ERROR: B300 SDK toolchain not found: $TOOLCHAIN_FILE"
  echo "[build] Download the official SDK-B300-6.8 archive and set POCKETBOOK_SDK_DIR."
  exit 1
fi

if [[ -x "$SDK_DIR/usr/bin/arm-obreey-linux-gnueabi-gcc" ]]; then
  CROSS_COMPILER="$SDK_DIR/usr/bin/arm-obreey-linux-gnueabi-gcc"
elif [[ -x "$SDK_DIR/usr/bin/arm-obreey-linux-gnueabi-clang" ]]; then
  CROSS_COMPILER="$SDK_DIR/usr/bin/arm-obreey-linux-gnueabi-clang"
else
  echo "[build] ERROR: no PocketBook ARM cross-compiler found under $SDK_DIR/usr/bin"
  exit 1
fi

export SDK_BASE="$SDK_DIR"
export POCKETBOOK_SDK_DIR="$SDK_DIR"
export PATH="$SDK_DIR/usr/bin:$PATH"
export LD_LIBRARY_PATH="$SDK_DIR/usr/lib:$SDK_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

echo "[build] PocketBook SDK cross-compiler:"
"$CROSS_COMPILER" --version

echo "[build] Configuring for the official B300 SDK 6.8 toolchain..."
cmake -S "$ROOT_DIR" -B "$BUILD_DIR" \
  -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$OUTPUT_DIR"

echo "[build] Compiling StoryBack.app..."
cmake --build "$BUILD_DIR" --parallel 2

if [[ ! -f "$APP_FILE" ]]; then
  echo "[build] ERROR: expected output was not generated: $APP_FILE"
  exit 1
fi

echo "[build] Verifying executable format and ABI..."
if ! readelf -h "$APP_FILE" | grep -Eq 'Class:[[:space:]]+ELF32'; then
  echo "[build] ERROR: output is not a 32-bit ELF executable."
  exit 1
fi
if ! readelf -h "$APP_FILE" | grep -Eq 'Machine:[[:space:]]+ARM'; then
  echo "[build] ERROR: output is not an ARM executable."
  exit 1
fi
if readelf -A "$APP_FILE" | grep -q 'Tag_ABI_VFP_args: VFP registers'; then
  echo "[build] ERROR: output uses the hard-float calling convention; PocketBook requires softfp."
  exit 1
fi

echo "[build] ELF attributes:"
readelf -A "$APP_FILE"
echo "[build] Runtime dependencies:"
RUNTIME_DEPS="$(readelf -d "$APP_FILE" | grep 'NEEDED' || true)"
printf '%s\n' "$RUNTIME_DEPS"
if ! grep -q 'Shared library: \[libinkview\.so' <<<"$RUNTIME_DEPS"; then
  echo "[build] ERROR: output does not declare a dynamic dependency on libinkview."
  exit 1
fi

if ! grep -q 'Shared library: \[libsqlite3\.so' <<<"$RUNTIME_DEPS"; then
  echo "[build] ERROR: output does not declare a dynamic dependency on libsqlite3 (Phase 4)."
  exit 1
fi
if ! grep -q 'Shared library: \[libcurl\.so' <<<"$RUNTIME_DEPS"; then
  echo "[build] ERROR: output does not declare a dynamic dependency on libcurl (Phase 4b)."
  exit 1
fi
MAX_GLIBC="$(readelf -V "$APP_FILE" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)"
echo "[build] Highest GLIBC symbol version required: ${MAX_GLIBC:-none}"

echo "[build] Done. Binary at $APP_FILE"
