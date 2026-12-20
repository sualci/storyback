# StoryBack - Build

How to set up the PocketBook SDK, build `StoryBack.app`, run the PC tests and check other models. To install and
configure the app as a user, see the [README](../README.md); for the code and its flow, see
[ARCHITECTURE.md](ARCHITECTURE.md).

## 1) Overview

| | |
|---|---|
| Target | PocketBook firmware 6.8+, developed on the Verse Pro Color (B300). One binary for every model |
| SDK | Official `SDK-B300-6.8.7z` (release `6.8` of `pocketbook/SDK_6.3.0`), outside the repository |
| Toolchain | CMake with the SDK's `share/cmake/arm_conf.cmake`: Clang 7.0.0, `arm-obreey-linux-gnueabi`, `-march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp` |
| Linked from the firmware | `libinkview`, `libfreetype`, `libsqlite3`, `libcurl` (7.82, NSS), `libpthread`, `libm`, `libdl`, `libc` |
| Bundled | miniz (`third_party/miniz`, static) |
| Output | `build/StoryBack.app` (ELF32 ARM, softfp, about 270 KB) |

The SDK has no published license: never commit or redistribute it. The build script does not download it.

## 2) Host requirements

Linux or WSL2 (Git Bash cannot run the toolchain's Linux binaries). Tested on WSL2 Ubuntu 24.04 with CMake 3.28.

```bash
sudo apt install build-essential cmake make binutils curl libc6-i386 python3
```

- CMake 3.21 or later; `readelf` and `nm` (binutils) are used by the scripts.
- The official 7-Zip (`7zz`) to extract the SDK (see below).
- Optional: `libsqlite3-dev` for the `recap` PC test (there is a workaround, see §5).

## 3) Set up the B300 SDK

1. Download `https://github.com/pocketbook/SDK_6.3.0/releases/download/6.8/SDK-B300-6.8.7z`
   (566,636,076 bytes, SHA-256 `7c4062ff329bfbbb7d74fea5eeadf5a55f477aa6b2260d38f068b875357b5ee8`).
2. Extract it with the **official 7-Zip** (`7zz`, from https://www.7-zip.org), keeping symbolic links:

   ```bash
   SDK_DIR="$HOME/.local/opt/pocketbook-sdk-b300-6.8"
   mkdir -p "$SDK_DIR"
   7zz x -snl -snld -y SDK-B300-6.8.7z -o"$SDK_DIR"
   ```

   Ubuntu's `7z` (p7zip 16.02) drops the sysroot's symbolic links (`libm.so`, `libdl.so`...) and linking then
   fails. 16 links in `etc/fonts/conf.d` (absolute paths) are skipped; they do not matter for building. If the
   archive creates an `SDK-B300` subfolder, use it as the SDK root: it must contain `share/cmake/arm_conf.cmake`
   and `usr/bin/arm-obreey-linux-gnueabi-clang`.
3. `arm_conf.cmake` has the fixed path `/BUILD/SDK-B300-6.8`; link it to the real location:

   ```bash
   sudo mkdir -p /BUILD && sudo ln -sfn "$SDK_DIR" /BUILD/SDK-B300-6.8
   ```

4. The SDK's x86-64 Clang needs `libtinfo.so.5`, which Ubuntu 24.04 does not ship (a link to version 6 fails
   because of symbol versioning). Extract `libtinfo5_6.3-2ubuntu0.3_amd64.deb` from the Ubuntu archive with
   `dpkg-deb -x` and copy its `libtinfo.so.5*` into `<SDK>/usr/lib/`. Nothing is installed on the system;
   `tools/build.sh` already adds `<SDK>/usr/lib` to `LD_LIBRARY_PATH`.

The SDK is looked for in `~/.local/opt/pocketbook-sdk-b300-6.8`; set `POCKETBOOK_SDK_DIR` if it is elsewhere.

## 4) Build

```bash
bash tools/build.sh
```

From Windows PowerShell: `wsl -d Ubuntu-24.04 -- bash tools/build.sh` (from the repository folder).

The script configures `build/cmake-b300-6.8`, builds `build/StoryBack.app` and then checks that it is ELF32 ARM,
does not use the hard-float convention, and declares `libinkview`, `libsqlite3` and `libcurl` as dependencies. It
prints the ELF attributes, the `NEEDED` libraries and the highest glibc symbol version required (currently
`GLIBC_2.7`).

Equivalent CMake commands:

```bash
SDK_BASE="$POCKETBOOK_SDK_DIR" cmake -S . -B build/cmake-b300-6.8 \
  -DCMAKE_TOOLCHAIN_FILE="$POCKETBOOK_SDK_DIR/share/cmake/arm_conf.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$PWD/build"
cmake --build build/cmake-b300-6.8 --parallel 2
```

Notes:
- The root `CMakeLists.txt` refuses to build without the cross toolchain; PC builds go through `tests/epub`.
- The shared libraries (`pbr_epub`, `pbr_common`, `pbr_ai`, `pbr_launcher`, `pbr_update`, `pbr_recap_core`) are defined once in
  `cmake/pbr_libs.cmake` and used by both the ARM build and the PC tests.
- `tools/config.example.txt` is embedded in the app at configure time (generated `build/.../generated/config_example.h`);
  the app writes it as `config.txt` the first time the user opens **Menu > AI settings**. Editing the file
  re-runs the configure step.
- A warning from `third_party/miniz/miniz.c` about large-file I/O is expected; any other warning is new.
  `gmake` "Clock skew" warnings when building on `/mnt/c` (NTFS) are harmless.
- The binary embeds build-host RPATHs (`/BUILD/SDK-B300-6.8/...`); they do not exist on the reader and do not
  affect how the firmware libraries are found.

## 5) PC (host) tests

```bash
bash tools/test-epub.sh
```

It builds `tests/epub` with the host GCC in `build/tests-epub` (Debug, `-Wall -Wextra -Wpedantic -Werror` for the
project's code) and runs ctest. No SDK, device or network is needed: the HTTP transport is a fake.

| Test | Covers |
|---|---|
| `epub` | ZIP, XML, CFI resolution, text before the position (including the anti-spoiler prefix test) |
| `epub_probe` | Smoke test of the `epub_probe` CLI |
| `ai` | Config file, Gemini and OpenAI-compatible requests/responses, retries, tail selection |
| `i18n` | UI texts in every language (none missing, same printf conversions as English, short title-row buttons) and language selection |
| `launcher` | Registration in `view.json` (title and icon) |
| `update` | Release check, version comparison, download and checked install of updates, SHA-256 |
| `recap` | Library database snapshot, session and cache, saved recaps, recap job. Needs SQLite headers |

`recap` is skipped (with a CMake warning) when SQLite's development files are missing. Either install
`libsqlite3-dev`, or copy **only** `sqlite3.h` from the SDK sysroot (`usr/arm-obreey-linux-gnueabi/sysroot/usr/include/`)
to a separate folder and configure with
`-DSQLite3_INCLUDE_DIR=<that folder> -DSQLite3_LIBRARY=/usr/lib/x86_64-linux-gnu/libsqlite3.so.0`.
Never point `SQLite3_INCLUDE_DIR` at the sysroot's whole `usr/include`: it pulls in the ARM libc headers (for
example the 32-bit `struct stat`) and the tests fail on PC although the code is correct.

Other PC tools:
- `recap_probe` (built with `recap`): runs the device pipeline on a copy of a real `explorer-3.db`.
- Real EPUBs (not stored in the repo): configure `tests/epub` with `-DPBR_REAL_EPUBS=<folder>` to add the slow
  `real_epubs` test, which runs `tools/validate_real_epubs.py` (Python 3, standard library only).

## 6) Package and install on the reader

```bash
bash tools/package-device-test.sh
```

Builds the app, runs the PC tests and stages in `build/device-test/` the files to copy (with their SHA-256):
`applications/StoryBack.app` and `system/storyback/config.example.txt`. It never touches a device.

Installation is manual: connect the reader over USB, copy `StoryBack.app` into its `applications` folder, eject
it, open **StoryBack** once from the Applications menu and restart the reader so the menu shows its icon and
name. The app does not modify `extensions.cfg`, file associations or the reader; it only writes its own data in
`system/storyback/` and its entry in `system/config/desktop/view.json` (with a backup). Uninstalling is described
in the README.

The build alone does not prove the app works on a device: check the list, one recap, a saved recap offline and
one error (for example without Wi-Fi) on the reader.

## 7) Other models (B288 compatibility)

`StoryBack.app` is built only with SDK-B300. The monochrome Verse (PB629) and Verse Pro (PB634) belong to the
B288 platform (community list from PocketBook's SDK 6.10 files; not an official statement). To check that the
same binary loads there, only the sysroot libraries and `inkview.h` of the official `SDK-B288-6.8.7z` are needed
(1,301,230,510 bytes, SHA-256 `b924fbeba90e9258854e910c2c29a3105e6fb9c6e0e6de4cb13a015be3fc23e2`); nothing from it
is executed.

```bash
bash tools/check-abi.sh <SDK-B288>/usr/arm-obreey-linux-gnueabi/sysroot [app]
```

The script finds every `NEEDED` library in that sysroot and checks that each undefined symbol of the app, with
its symbol version, is defined there; it also compares glibc versions and rejects a hard-float `libinkview`. Run
it again after adding a library or a new InkView call.

Last result (2026-12-08): OK. All libraries exist with the same sonames (glibc 2.23, libcurl 7.82.0, SQLite,
FreeType, `libinkview.so`), the 131 undefined symbols are all defined, the app needs glibc up to 2.7, and the
libraries are ARMv7/VFPv3/softfp like the app. `inkview.h` is identical in both SDKs.

Not verified: the B288 SDK ships no themes, so the theme icon names the app uses are only known to exist in the
B300 themes (`workdir/system/themes/*.pbt`). Newer firmware (6.10+) may change libraries. Nothing has been run on
a B288 device.

## 8) Launcher icon

```bash
python3 tools/make_icon.py
```

Regenerates the launcher icon (`assets/launcher/` and `src/ui/inkview/storyback_icons.h`, in every size of the
firmware's app icons). Python 3 standard library only. The icons inside the app are not generated: they come
from the reader's theme at run time.
