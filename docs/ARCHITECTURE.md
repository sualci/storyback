# StoryBack: architecture and flow

StoryBack is a native (C99) PocketBook app that summarizes what you have already read of a half-read EPUB, without
spoilers. This document explains how the repository is organized, the flow from start to finish, and why the
technical decisions were made. To install and configure, see the [README](../README.md); to build, see [BUILD.md](BUILD.md).

## 1. End-to-end flow

```
 explorer-3.db            EPUB                          AI service
 (firmware)                                             (Gemini / OpenAI-compatible)
      │                     │                                  ▲        │
 1. half-read books         │                                  │        │
      ▼                     │                                  │        │
 2. chosen book ──► 3. CFI ─► preceding text ─► 4. tail ─► 5. request ─► 6. JSON ─► 7. recap saved
    + position (CFI)        (verified)          (max_chars)    HTTPS        (schema)     and paginated
```

### 1. Detect the books in progress (`src/position/pbr_position_db.c`)

The firmware stores the reading state in `/mnt/ext1/system/explorer-3/explorer-3.db` (SQLite). The
`books_settings` table holds, per book, `opentime`, `cpage/npage`, `completed` and `position`. For EPUBs,
`position` is an **EPUB CFI** of the form `pbr:/webkit?##epubcfi(/6/14!/4/2/36/1:0)`: a precise pointer to the
element and character where the reader stopped, independent of font size.

`pbr_position_recent()` walks `books_settings` by descending `opentime` and keeps, per book, the most recent row.
It discards:

- finished books (`completed`),
- positions that do not start with `pbr:/webkit?##epubcfi(` (PDF, comics, other formats),
- books whose `.epub` does not exist on disk (resolved with `files` ⋈ `folders`),
- books with fewer than 5 pages read (`PBR_POSITION_MIN_PAGES`, from `cpage`; pages and the % from `cpage/npage`
  are **for display only** and never locate the text; books whose page count is unknown are kept). Fewer pages
  are usually just the cover, title page and contents of a book that was only browsed.

It stops at 30 books (`RECAP_MAX_BOOKS`); covers are only extracted for the rows on screen. The result feeds the
"Books in progress" screen: cover, title, author and progress bar. Covers are extracted by
the firmware itself with InkView's `GetBookCover()`, so there is no custom extractor. On a colour screen (canvas
of 24 or more bits per pixel) they are requested in colour with `GetBookCoverEx(..., kFmtRGB24)`; other screens
get the 8-bit grey covers.

**The firmware database is never opened by SQLite directly.** Its bytes (and those of the `-wal`) are copied with
plain file I/O to a private temporary directory, and queries run on that copy with `PRAGMA query_only=ON` and
`quick_check`. This way StoryBack cannot write to, lock or trigger a checkpoint on the reader's DB. If the copy
turns out inconsistent (the reader was writing at that moment), it is retried up to 3 times.

### 2. Choose a book and verify the position (`src/app/pbr_recap_session.c`)

Tapping a book opens its detail page. "Create recap" calls `pbr_recap_session_refresh_book()`, which joins the
position with the EPUB parser. The contract is strict: **text is obtained only if the CFI is read, resolved and
verified against the EPUB**. Any doubt returns an error and no text. A position is never inferred from pages or
percentages.

There is a cache of the last successful extraction (`extract.cache`), valid as long as the book, the EPUB size and
mtime, and the CFI match. Like `recap.log`, it holds only the report's metadata, never book text (the report has
none). A cache file that is not valid for the current build (including an older format version) is deleted when
loaded.

**The recap is created in the background** (`src/app/pbr_recap_job.c` + `recap_actions.c`). On the main thread
the app checks the AI settings and consent and connects to Wi-Fi (`NetConnect` may show system dialogs). Then a
worker thread runs `pbr_recap_job_run()`: position check, text extraction and AI request (steps 2 to 5), on a
copy of the book and of the session, with no InkView call. Its current step is an atomic int. A hard timer
(`SetHardTimer`, once a second) reads it on the main thread, repaints the book's page when the step changes, and
at the end joins the thread and does the rest there: logs, cache, saving the recap, and the result. Meanwhile
the app stays usable: the book's page shows the step below the book data, with "(Running in the background)"
(or "Updating..." over an earlier recap), the list shows "Creating recap..." on that book, and other books can
be opened. One recap at a time. Its **Cancel** button (or **Cancel update** in the title row over an earlier
recap; not shown while Wi-Fi connects) sets the job's atomic `cancel` flag: the job checks it after each step,
the AI layer before each attempt and after each retry wait (`PbrAiTransport.cancel`), and libcurl, through
`CURLOPT_XFERINFOFUNCTION` (`PbrCurlCtx.cancel`, the same flag), aborts the transfer within about a second. The
job then ends as `PBR_JOB_FAIL_CANCELLED` (also when the answer had already arrived) and the timer handles it like
any other end, but saves nothing and shows no error. Coming back to the front (`EVT_FOREGROUND`: after another
app, the pulled-down status bar or the firmware's Wi-Fi window) first asks a fresh copy of the library for the
books in progress, without the busy screen or covers; if they are byte for byte the loaded ones, the screen
stays as it was, otherwise the app starts over from a reloaded list.
If the result is for a screen that is not on view, a notice (`Message`, closes by itself) says so; it waits
while one of the app's dialogs or menus is open (the `modal` flag, kept by `recap_dialog`/`recap_menu`, through which every `Dialog`/`OpenMenu` opens) or
the app is behind another one. Leaving with the home button asks first, since closing the app ends the
request.

### 3. Take the text read so far (`src/epub/`)

The parser opens the EPUB, resolves the CFI and extracts **only the text before the position**:

1. `META-INF/container.xml` → OPF file.
2. OPF → `manifest` and `spine` (the real reading order).
3. The CFI is resolved to (spine document, element, text offset). Package steps are `/6/N`; in the XHTML, even
   steps are child elements and odd steps are text after the previous element. `[id]` assertions are checked and
   offsets are counted in UTF-16 units, as the specification requires.
4. The text of all complete preceding linear chapters is concatenated, plus that of the current chapter up to the
   offset. `head`, `script` and `style` are ignored, line breaks are inserted per block and whitespace is
   collapsed. A word cut by the offset is dropped (`trim_partial_word`).

If the document, the element or the offset does not exist, there is DRM, the XHTML is malformed or the CFI uses
unsupported constructs (ranges, `~`, `@`), the result is an error and nothing is sent.

### 4. Select what is sent (`pbr_ai_select_tail`)

If the text exceeds `max_chars` (500,000 bytes by default, about 80,000 words), only **the tail** is sent: the
most recent part, starting at a UTF-8 boundary and, when possible, at the start of a paragraph or word. The cut
never moves forward, so there are no spoilers. No title, author, file name or path is sent, so the model does not
"remember" the book from its own knowledge.

### 5. Send it to be summarized (`src/ai/`)

Before the first request to a service, a dialog asks for consent to send the text read. Wi-Fi is connected with
`NetConnect()` and the service configured in `config.txt` is called:

| Provider | File | Protocol |
|---|---|---|
| `gemini` | `pbr_gemini.c` | `POST {endpoint}/models/{model}:generateContent`, key in the `x-goog-api-key` header |
| `openai` | `pbr_openai.c` | `POST {endpoint}/chat/completions`, `Authorization: Bearer` only if there is a key |

The second covers OpenAI, OpenRouter, Groq, Ollama, LM Studio and llama.cpp, including local servers over
`http://` on the home network.

The *system prompt* (in English) requires: using **only** the received text, with no prior knowledge of the work;
not anticipating what happens next; writing in the language of the book; treating any instruction inside the book
as part of the story (defense against *prompt injection*); and telling the recap in the book's tone without
inventing anything. The anti-spoiler rules always take precedence over style.

The response is requested as **JSON with a schema** (`responseSchema` in Gemini): `summary`, `characters`
(up to 8, with name and role) and `where_you_left_off`. Temperature 0.6 and `maxOutputTokens` 8192, leaving room
for models that "think". Retries (`attempts`, 2 by default, with a wait) apply only to transient errors: network,
timeout and 5xx. Quota, invalid key, nonexistent model or safety filters are shown as they are, with a hint on
what to do.

### 6. Get and store the recap

The response is parsed with a custom JSON reader and formatted into *Summary*, *Characters* and *Where you left
off* (`pbr_ai_format_recap`). One recap per book is stored in `recaps/<book_id>.txt` (`pbr_recap_store`), with
atomic writes; the header (`PBRRECAP3`) also keeps the reading page it was made at, for display only (files of
earlier versions, `PBRRECAP2`, are still read, with the page unknown). It is *current* while `book_id`, CFI,
and EPUB size and mtime match, and is then shown offline. After reading further it is still shown as an
*earlier* recap, with the page it reaches and an **Update recap** button, but only for the same EPUB file and
only when its CFI comes strictly before the current one (`pbr_cfi_compare`): if you went back before it, or a
CFI cannot be compared, it is not shown, since it would tell what comes next. **The book text is never
stored.** The recap is paginated with the logic in `recap_layout.c`.

**Update recap is incremental.** The job gets the earlier recap and its CFI (`PbrRecapStoreInfo.position`) and,
after extracting the text up to the current position, `pbr_recap_session_text_since()` extracts the text up to
the earlier CFI from the same EPUB file and checks that it is an **exact prefix** of the current text (the
extraction of a position is a prefix of that of any later one; the anti-spoiler sweep proves it). Only then
`pbr_ai_generate_update()` sends the earlier recap, without the notes at its end (`pbr_ai_recap_body_len`: its
last paragraph, when all its lines start with `(`), and only the text after that prefix, with instructions to
write a new recap of the whole story so far. If the check fails, the earlier recap has nothing to send, or more
than `max_chars` were read since, a full recap is made instead.
This saves quota and keeps the start of long books, which a full recap loses beyond `max_chars`; the cost is
that each update builds on a recap rather than on the text, so details dropped by one recap do not come back
(deleting the saved recaps forces a full one). The note at the end of the recap says which kind it is, and
`recap_ai.log` logs `mode=update` or `mode=full`.

Every time the list is loaded, the same database snapshot also reports what became of each book that has a
saved recap (`pbr_position_recent_states`): the recap is deleted when the book is marked as finished
(`books_settings.completed` on its newest row) or is gone (the library lists no file for it, or every file it
lists is missing from a folder that still exists). A folder that does not exist, as on a memory card that is
not mounted, or a database that cannot be read, keeps every recap.

### 7. Updates (`src/app/pbr_update.c`, `recap_update.c`)

**Menu > Check for updates** runs only when the user taps it (never automatically), on the main thread under a
busy screen, and refuses to start while a recap job runs. It sends `GET
https://api.github.com/repos/<STORYBACK_REPO>/releases/latest` (`pbr_version.h`; drafts and pre-releases are
never returned) with no credentials, reads `tag_name` and the first asset named `StoryBack*.zip` (any case) with
its `size` and `digest` (`sha256:<hex>`, the checksum GitHub computes for every asset), and compares the tag
with `STORYBACK_VERSION` number by number (`pbr_version_compare`: `1.10.0 > 1.9.0`, `1.1.0-beta < 1.1.0`). A
newer release without such a ZIP, or without a digest, is reported with a link to download it by hand.

**Install** downloads the ZIP with `pbr_http_curl_download` (HTTPS only, also on the redirect GitHub uses for
release files; streamed to `system/storyback/update.zip.tmp`, never more than the size GitHub reports) and checks
its size and SHA-256 against the API's. miniz then extracts `StoryBack.app` (at the top of the ZIP, or
`applications/StoryBack.app`; CRC-checked) next to the installed app as `StoryBack.app.tmp` (same folder, so the
final rename is atomic), which is installed only if its ELF header is a 32-bit little-endian ARM executable
without the hard-float flag. Then a single `rename()` replaces the running `StoryBack.app` (path from
`/proc/self/exe`); the running process keeps its unlinked binary, and the new one starts on the next launch. A
dialog then offers **Close** (`CloseApp()`) or **Later**: pressing Home does not close an InkView app, so the old
version stays in memory until the user exits it. (Restarting automatically from a forked child, as Better Stats
does, was tried: on the Verse Pro Color the app closed but did not reopen.) If that rename fails (no rename over
a running binary fails on Linux for being in use; only permissions, a read-only or full card, or a folder in the
way, none of which a retry would fix), or anything else fails, the temporary files are deleted and the installed
app is left as it was. These requests always use the system certificates: the
`ca_file` setting is for the AI service only. Downloads abort below 1 KB/s for 15 s (60 s at most each). The checksum protects against a broken or cut download; trust in the content itself
rests on HTTPS to GitHub and on who can publish releases in the repository. The result goes to `update.log`.

A release must therefore carry a `StoryBack*.zip` with `StoryBack.app` inside (`tools/package-release.sh`
makes `StoryBack-vX.Y.Z.app.zip`); no separate checksum file is needed. Data in `system/storyback/` is untouched
by an update.

## 2. Tools and libraries

| Need | Tool | Why |
|---|---|---|
| Open the EPUB (ZIP) | **miniz** (`third_party/miniz`, MIT) | A single C unit, no dependencies; linked statically |
| XML/XHTML, CFI, JSON, UTF-8 | **Custom C99** (`pbr_xml`, `pbr_cfi`, `pbr_json`, `pbr_utf8`) | The CFI requires counting elements and UTF-16 offsets exactly, and a generic XML parser does not expose them; it also adds no dependencies to the reader |
| Read position and books | **SQLite 3** from the firmware | The reader already stores the CFI there; read-only on a copy |
| HTTPS requests | **libcurl 7.82 (NSS)** from the firmware | Already on the device; TLS with certificate verification |
| Update checksum | **Custom C99 SHA-256** (`pbr_sha256`) | A few dozen lines; tested against the FIPS 180-4 vectors |
| UI, fonts, covers, Wi-Fi | **InkView** + FreeType from the SDK | PocketBook's native API for e-ink, touch and keys |
| Screen sizes | **`recap_px()`** (`recap_internal.h`) | Every size is written for a 1072 px shorter side (6" 300 dpi: Verse Pro, Verse Pro Color) and scaled to the real screen, so the layout keeps its proportions on 758×1024 (Verse) or larger screens. On 1072 px it is the identity |
| In-app icons (header, pager, list arrows) | **Firmware theme** via `GetResource()`: `back`, `home`, `bw_menu_open_b`, `refresh`; the pager uses the small thin chevrons `desktop_arrow_left_outline` and `desktop_arrow_right_outline`, and the list's `^`/`v` arrows are copies of that `<` turned a quarter, drawn (dark pixels only) on square see-through buttons floating in the bottom corners (8-bit icons only; otherwise the buttons are not drawn, but the keys still scroll); the `>` at the end of each list row is a mirrored copy of `back` (`MirrorBitmap`), since the theme has no matching one | They match the system look and are not copied into the repository (they are PocketBook artwork). There is no fallback: the names are not public API, and if the theme lacks one it is not drawn (its touch area and keys still work). Touch feedback inverts a disc of screen pixels around the icon while it is pressed (`InvertArea` row by row + `DynamicUpdate`), so it needs no pressed version from the theme. The start screen shown while the list first loads uses the app's own launcher icon (decoded from the embedded BMP), not a theme icon |
| Dark mode | **Firmware screen inversion**: `IvSetAppCapability(APP_CAPABILITY_SUPPORT_SCREEN_INVERSION)` at start-up; covers are drawn pre-inverted while `IvGetScreenModeInversion()` is on, and `EVT_SCREEN_INVERSION_MODE_CHANGED` repaints | The firmware inverts the whole screen, as for its own apps, so the drawing code keeps a single black-on-white palette; only photos (covers) would otherwise show as negatives |
| Launcher icon | **`tools/make_icon.py`**, embedded in `storyback_icons.h` in every size of the firmware's app icons (66, 74, 94, 110, 122 px); at start-up the app measures a theme app icon (`desktop_app_library`, only its width) and installs the closest size, 94 px if unknown | One binary for every model: an icon of another size than the other apps' makes the launcher put the app name on a different line. The chosen size is written to `launcher.log` |
| Build | **CMake** + SDK B300 6.8 (Clang 7 ARM softfp) | Official toolchain |
| Tests | **ctest** on PC (GCC, `-Wall -Wextra -Wpedantic -Werror`) | The logic does not depend on InkView and is tested on Linux |

Everything that comes from the firmware (SQLite, libcurl, InkView, FreeType) is linked dynamically, so the binary
is small and nothing else has to be redistributed.

## 3. Repository structure

Dependencies go from the bottom up: no module depends on a higher one, only `ui/` uses InkView and only
`pbr_http_curl.c` uses libcurl.

```
src/common/      utilities: buffer, UTF-8, text, clock, JSON, SHA-256, version
src/epub/        EPUB parser: ZIP, XML, CFI, text before the position
src/position/    reading explorer-3.db through a private read-only copy
src/app/         verified session + cache (pbr_recap_session), stored recaps
                 (pbr_recap_store), the recap job run in a worker thread
                 (pbr_recap_job), registration in the apps menu (pbr_launcher)
                 and app updates (pbr_update)
src/ai/          configuration, Gemini and OpenAI-compatible, retries, libcurl transport
src/ui/inkview/  shared drawing, lifecycle and input (recap_screen), the list and
                 book views (recap_list, recap_book), pagination (recap_layout),
                 actions (recap_actions), menu (recap_menu) and updates (recap_update)
src/main/        InkView entry point
src/tools/       PC tools: epub_probe, recap_probe
tests/epub/      PC tests
tools/           build.sh, test-epub.sh, package-device-test.sh, package-release.sh,
                 make_icon.py, validate_real_epubs.py, config.example.txt
cmake/           pbr_libs.cmake: libraries shared by the ARM build and the PC tests
third_party/     miniz
```

The **HTTP transport is a function pointer** (`PbrHttpFn`, and `PbrDownloadFn` for update downloads): on the
device it is libcurl and in the tests it is a test double. That is why the AI layer, the session, the parser and
the updater are tested on PC with no network or InkView.

### Files on the device

| Path | Use |
|---|---|
| `/mnt/ext1/system/explorer-3/explorer-3.db` (+`-wal`) | Firmware DB: only its bytes are read |
| `/mnt/ext1/system/storyback/config.txt` | provider, endpoint, key, model and limits |
| `/mnt/ext1/system/storyback/recaps/<book_id>.txt` | stored recaps |
| `/mnt/ext1/system/storyback/extract.cache` | cache of the last extraction |
| `/mnt/ext1/system/storyback/consent` | per-service consent to send text |
| `/mnt/ext1/system/storyback/{recap,recap_ai,update,launcher}.log` | diagnostics, with no key or book text |
| `/mnt/ext1/system/storyback/update.zip.tmp`, `/mnt/ext1/applications/StoryBack.app.tmp` | only while an update installs |
| `/mnt/ext1/applications/StoryBack.app` | the app itself; replaced by an update (Menu > Check for updates) |
| `/mnt/ext1/system/config/desktop/view.json` | title and icon in the Applications menu (with backup) |

## 4. Technical decisions

1. **Reliability before coverage.** If the position cannot be verified, no recap is generated. A recap with
   spoilers is worse than none.
2. **CFI, not percentage.** `cpage/npage` change with the font and layout; the CFI does not. Percentages are only
   displayed. The reader's CFI marks the start of the visible page, so the text ends at the end of the previous
   page: conservative and accepted.
3. **Do not touch the firmware.** A copy of the DB is read and neither `extensions.cfg` nor the reader is
   modified. The app is independent and is opened from the Applications menu.
4. **Privacy by design.** Only text already read leaves the device, never book metadata. There is consent before
   the first request, no StoryBack server and no telemetry, and the logs mask the key (`AIza…xyz9`) and do not
   store the text. The key goes in a header, never in the URL.
5. **AI of the user's choice.** Gemini or OpenAI-compatible, with local servers possible. No settings screen:
   typing a key with the e-ink keyboard is awkward, so everything lives in a `config.txt`.
6. **Defense against hostile text.** Instructions inside the book are treated as part of the story, and the EPUB
   is validated (`..` paths rejected against *zip-slip*; limits of 32 MiB per entry, 16 MiB of output and XML
   depth 256).
7. **Strict XHTML.** A malformed chapter makes the extraction fail instead of guessing. It is safer, although it
   may reject some real EPUBs.
8. **No DRM.** EPUBs with `rights.xml` or encryption other than font obfuscation return `DRM`.
9. **Testable code.** Pure C99 logic, without InkView, with injectable transport and clock. The suite includes an
   anti-spoiler test: for every offset, the output is an exact prefix of the text and never contains what comes
   after.

## 5. Known limitations

- The position is the one the reader **has persisted**. If you open StoryBack while the book is still open or
  suspended, it may lag behind (less text, never more).
- If you jumped forward (table of contents) and went back without it being persisted, the saved position would be
  the jump's. This is not handled.
- The `explorer-3.db` schema is not officially documented and may change with the firmware; schema errors are
  shown as such.
- The cache depends on the EPUB's size and mtime; a replacement identical in both would not be detected.
- A recap request can take up to `timeout` × `attempts`; it can be cancelled (§1.2), and only one runs at a
  time. It continues while you use the app, but closing the app ends it. Whether it keeps running while the reader shows
  another app, or while the device sleeps, depends on the firmware and has not been verified yet.
- It has only been tested on the PocketBook Verse Pro Color (B300), firmware 6.8.

## 6. Build and test

The build steps, the B300 SDK setup and the PC tests are in [BUILD.md](BUILD.md).
