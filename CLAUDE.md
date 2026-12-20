# CLAUDE.md

StoryBack: native C99 app for PocketBook e-readers (target: Verse Pro Color B300, firmware 6.8). It lists half-read EPUBs and asks an AI (Gemini or any OpenAI-compatible service) for a spoiler-free recap of the text before the reader's saved position (EPUB CFI). Version in `src/common/pbr_version.h`. Docs are in English.

## Commands

Build and tests run on Linux or WSL2 (on Windows, run the commands inside WSL), from the repo root. The ARM build needs the official PocketBook SDK B300 6.8, by default in `~/.local/opt/pocketbook-sdk-b300-6.8` (override with `POCKETBOOK_SDK_DIR`); setup in `docs/BUILD.md`.

```bash
bash tools/build.sh                 # ARM build -> build/StoryBack.app (checks ELF32 ARM softfp, libinkview/libsqlite3/libcurl)
bash tools/test-epub.sh             # PC tests via ctest (GCC, -Werror) in build/tests-epub
bash tools/package-device-test.sh   # build + test + stage the files to copy in build/device-test/
python3 tools/make_icon.py          # regenerate the launcher icon
bash tools/check-abi.sh <sysroot>   # can the built app load with another SDK's libs (e.g. SDK-B288)?
```

- Build only produces `build/StoryBack.app`; installing it on the reader is manual (copy to `applications/`).
- Tests: `epub`, `epub_probe`, `ai`, `i18n`, `launcher`, `update`, `recap` (sources in `tests/epub/`). Real-EPUB check: `tools/validate_real_epubs.py`.
- `recap` needs SQLite headers and is skipped without them: install `libsqlite3-dev`, or copy only `sqlite3.h` from the SDK sysroot to a separate folder and pass `-DSQLite3_INCLUDE_DIR=<that folder> -DSQLite3_LIBRARY=/usr/lib/x86_64-linux-gnu/libsqlite3.so.0` to the `tests/epub` CMake configure. Never point it at the SDK's whole `usr/include` (its ARM libc headers break the PC build). See `docs/BUILD.md`, "PC (host) tests".
- A warning from `third_party/miniz/miniz.c` about large-file I/O is expected; any other warning is new.
- Root `CMakeLists.txt` refuses non-cross builds; PC tests use `tests/epub/CMakeLists.txt`. Shared libs (`pbr_epub`, `pbr_common`, `pbr_ai`, `pbr_launcher`, `pbr_update`, `pbr_recap_core`) live once in `cmake/pbr_libs.cmake`.
- SDK setup quirks (`/BUILD/SDK-B300-6.8` symlink, `libtinfo.so.5`, use `7zz` not p7zip): `docs/BUILD.md` §3.

## Architecture

Details in `docs/ARCHITECTURE.md`. Dependencies go bottom-up; only `src/ui/` uses InkView and only `src/ai/pbr_http_curl.c` uses libcurl.

```
src/common/      buffer, UTF-8, text, clock, JSON, SHA-256, version
src/epub/        ZIP (miniz), XML, CFI, text before position
src/position/    reads explorer-3.db via a private read-only copy
src/app/         recap session + cache, recap store, recap job (worker thread), launcher registration, updates (GitHub release, checked install)
src/ai/          config, Gemini / OpenAI-compatible, retries, curl transport
src/ui/inkview/  screens, layout, actions, menu, updates
src/main/        InkView entry point
src/tools/       PC-only tools (epub_probe, recap_probe)
tools/config.example.txt   embedded into the app at build time (generated config_example.h)
```

## Rules to preserve

- **No spoilers, reliability first**: text is extracted only if the CFI is read, resolved and verified; otherwise error and nothing is sent. Never infer position from pages/percentages (those are display-only).
- **Privacy**: send only already-read text (tail up to `max_chars`); never title, author, filename or path. Consent before the first request. No telemetry; update checks (GitHub) only when the user taps them, never automatic, with no user data. Logs must not contain the API key or book text; the key goes in a header, never the URL. Book text is never stored.
- **Do not touch the firmware DB**: copy its bytes and query the copy with `query_only`; never modify `extensions.cfg` or the reader.
- Strict XHTML parsing; reject DRM; zip-slip and size/depth limits.
- All in-app icons (header back/home/menu/refresh, pager and list arrows) come only from the firmware theme at runtime (`GetResource`, names in `docs/ARCHITECTURE.md` §2). No fallback: if one is missing, nothing is drawn. Do not add built-in replacements. Never copy PocketBook theme artwork into the repo. `tools/make_icon.py` only draws the launcher icon. The SDK ships the themes in `workdir/system/themes/*.pbt`.
- UI sizes (fonts, margins, rects, offsets) are design pixels for a 1072 px shorter side and always go through `recap_px()` / `px()`; never use raw pixel constants in drawing code (1 px rules excepted). Only tested on the Verse Pro Color (1072×1448); other models are untested.
- One binary for all models: built with SDK-B300, and checked with `tools/check-abi.sh` against SDK-B288 (Verse, Verse Pro). After adding a library or InkView call, re-run that check (`docs/BUILD.md`, "Other models").
- HTTP transport is a function pointer (`PbrHttpFn`) so the AI layer, session and parser are testable on PC without network/InkView. Keep logic pure C99 and injectable.
- User data lives in `system/storyback/` on the reader (`config.txt`, `recaps/`, `extract.cache`, `consent`, logs). Changing any format there needs a plan for existing files.

## Release / versioning notes

- Commits: Conventional Commits in English (`feat:`, `fix:`, `docs:`, `refactor:`, `test:`, `chore:`, `perf:`, `!` for breaking). `main` should always build and pass tests.
- User-visible changes go under `## [Unreleased]` in `CHANGELOG.md`.
- A release updates version in three places: `src/common/pbr_version.h`, the `Version X.Y.Z` line in `README.md`, and `CHANGELOG.md`; then tag `vX.Y.Z`. The GitHub release (full release, not draft/pre-release) must attach one `StoryBack*.zip` with `StoryBack.app` inside, made by `bash tools/package-release.sh` (`build/release/StoryBack-vX.Y.Z.app.zip`); Menu > Check for updates downloads it and checks it against the SHA-256 GitHub computes for the asset (`digest` in the API), so no checksum file is uploaded. The tag must be a plain `vX.Y.Z` (compared numerically with the installed version). Also update, as relevant: `tools/config.example.txt` + README config table (config format), `PRIVACY.md` (what is sent/stored), `PBR_RECAP_CACHE_VERSION` in `src/app/pbr_recap_session.h` (extraction/cache change), `docs/`.
- Never commit `config.txt`, logs, keys, `build/` or `.claude/` local files.

## Known doc issues

- Always refer to the app as `StoryBack.app` (output: `build/StoryBack.app`), never `PocketBookRecap.app` (the old name, still mentioned only by `tools/package-device-test.sh` to remove it from the reader).
