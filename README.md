# StoryBack

**StoryBack** is a native app for PocketBook e-readers that helps you get back into a book you left half-read.
It lists the EPUB books you have started and, for the one you pick, asks the AI of your choice (Google Gemini,
any OpenAI-compatible service, or your own AI running at home) for a recap of
**what you have read up to your exact position**: the plot so far, the main characters and the scene where
you stopped. Nothing after your position is ever sent, so the recap cannot spoil what comes next.

The recap is written in the language of the book. The app itself is available in **English and Spanish**: it
follows the language of the reader, or you can force it with `language=en` / `language=es` in `config.txt`.

Version 1.0.0 — see [CHANGELOG.md](CHANGELOG.md).

## Features

- **Books in progress** list: the EPUB books you have started and not finished, with cover, author and progress.
- **Spoiler-free recaps**: the text before your position is taken from the EPUB itself, using the exact
  position (EPUB CFI) saved by the PocketBook reader. If that position cannot be verified, nothing is sent.
- **Saved recaps**: a recap is kept on the reader and shown again, without any connection. After you read
  further it stays on screen, with the page it reaches and an **Update recap** button. It is deleted when you
  finish the book or remove it from the reader.
- **Recaps in the background**: while a recap is being created you can go back to the list or open other
  books; a notice tells you when it is ready.
- **Bring your own AI**: you choose the service, the model and the token in `config.txt`. Requests go straight
  from the reader to that service; there is no StoryBack server.
- Works with UTF-8, UTF-16 and Latin-1/Windows-1252 EPUBs, and any alphabet the reader can display.
- Follows the reader's dark mode.
- Custom icon and name in the reader's Applications menu.

## Requirements

- A PocketBook with firmware 6.8 or later. Developed and tested on the **PocketBook Verse Pro Color (B300)**.
  The interface adapts to the screen size, and the same app loads against the libraries of the monochrome
  models' SDK (B288), so other models such as the Verse, Verse Lite and Verse Pro should work too, but they
  have not been tried on a real device.
- An AI service and, usually, an API key: for example a free Google Gemini key from
  [aistudio.google.com/apikey](https://aistudio.google.com/apikey) or a free OpenRouter key from
  [openrouter.ai/settings/keys](https://openrouter.ai/settings/keys) (free tiers have usage limits), another
  OpenAI-compatible service, or a local server such as Ollama (no key needed). See [Configuration](#configuration).
- Wi-Fi on the reader when creating a recap.

## Installation

1. Connect the reader to your computer with USB and accept the data-transfer prompt on the reader.
2. Copy `StoryBack.app` into the `applications` folder of the reader.
3. Eject the reader safely and open **StoryBack** from the Applications menu once.
4. Restart the reader so the Applications menu shows the StoryBack icon and name.

To uninstall, delete `applications/StoryBack.app`, `applications/icons/storyback*.bmp`, the
`system/storyback` folder and the `U_storyback` entry of `system/config/desktop/view.json` (StoryBack saved the
original as `view.json.storyback-backup`).

## Configuration

StoryBack has no settings screen for the AI: typing a token on an e-ink keyboard is awkward, so everything is
in one text file on the reader, `config.txt`.

### 1. Get the example file

Take [`tools/config.example.txt`](tools/config.example.txt) from this repository (open it and use **Download
raw file**) and rename it to `config.txt`. It lists every setting with comments.

You can also let the reader create it: open **Menu > AI settings** once and StoryBack writes the same example
to the right place and tells you where it is.

### 2. Put it on the reader

1. Connect the reader to your computer with USB and accept the data-transfer prompt on the reader.
2. In the reader's internal storage, open the `system` folder and create a `storyback` folder inside it if it
   is not there yet.
3. Copy `config.txt` there, so that it ends up as **`system/storyback/config.txt`** (on the reader itself:
   `/mnt/ext1/system/storyback/config.txt`).
4. Edit it with any plain-text editor (Notepad, TextEdit...) using one of the examples below, save it, and
   eject the reader safely.

Lines are `key=value`; lines starting with `#` are ignored. Your key is never written to the logs.

### 3. Choose your AI: two free examples

**Google Gemini** (free tier, with daily limits)

1. Sign in with a Google account at [aistudio.google.com/apikey](https://aistudio.google.com/apikey) and
   choose **Create API key**.
2. Paste the key in `config.txt`:

```
provider=gemini
api_key=PASTE_YOUR_API_KEY_HERE
model=gemini-flash-latest
```

**OpenRouter** (free models)

1. Create an account at [openrouter.ai](https://openrouter.ai) and create a key at
   [openrouter.ai/settings/keys](https://openrouter.ai/settings/keys).
2. Paste the key in `config.txt`:

```
provider=openai
endpoint=https://openrouter.ai/api/v1
api_key=PASTE_YOUR_API_KEY_HERE
model=openrouter/free

language=es
max_chars=100000
timeout=90
attempts=2
```

`openrouter/free` picks one of OpenRouter's free models for each request, so the quality of the recap can
change from one to the next; free models often accept less text, hence `max_chars=100000` (about 16,000 words).
The last four lines are optional: `language=es` shows the app in Spanish (leave it out to follow the reader's
language), and the rest are explained in the table below.

**Other services.** `provider=openai` works with any OpenAI-compatible service (OpenAI, Groq, LM Studio,
llama.cpp...): set `endpoint` to its base URL. For your own AI at home, use `http://` and your computer's
address; no key is needed:

```
provider=openai
endpoint=http://192.168.1.50:11434/v1
model=llama3.1:8b
```

Whichever service you choose, its own terms apply to what you send (see [Legal notice](#legal-notice)).

### All settings

| Key | Default | Meaning |
|---|---|---|
| `provider` | `gemini` | `gemini` or `openai` (OpenAI-compatible) |
| `endpoint` | Gemini / OpenAI URL | Base URL of the service (`https://`, or `http://` for a local server) |
| `api_key` | none | Access token. Optional for local servers |
| `model` | `gemini-flash-latest` | Model name. The default always points to Google's current Flash model; write a version (e.g. `gemini-3.5-flash`) to pin it. Required with `provider=openai` |
| `language` | `auto` | App language: `en`, `es` or `auto` (the reader's language; English if unsupported) |
| `max_chars` | `500000` | Bytes of read text sent at most (only the most recent part, about 80,000 words). Lower it for small local models |
| `timeout` | `90` | Seconds per attempt |
| `attempts` | `2` | Attempts for temporary errors |
| `ca_file` | none | Root certificate file, only if the secure connection fails |

**Menu > Test AI connection** checks Wi-Fi and that the configured server answers (it sends no key and no text).

## Usage

1. The start screen lists the books you have started and not finished (at least 5 pages read), up to the 30 most
   recently opened. The list is reloaded every time
   you come back to StoryBack; tap the refresh button (top right) to reload it at any other time.
2. Tap a book. Its strip shows the cover, progress and last reading date.
3. Tap **Create recap**. If the AI is not set up yet, StoryBack tells you where to do it (see Configuration). The first time, it asks for your consent to send the text to your AI service.
4. The recap appears below the book strip. Turn pages with the arrows, the page keys, or by tapping the left or
   right half of the text.

The menu also has **Delete saved recaps** (frees space) and **About**.

If something fails, the screen says why and what to do (no Wi-Fi, invalid key, quota, unsupported EPUB...).
The logs `system/storyback/recap.log`, `recap_ai.log` and `launcher.log` help with problems; they never contain
the API key or the book text.

## Privacy

When you create a recap, StoryBack sends **the text of the book that you have already read** (up to `max_chars`,
the most recent part) to the AI service you configured, with your token. It does not send the title, the
author, the file name or anything after your position. Nothing else leaves the reader: no analytics, no
telemetry, no StoryBack server. The service processes the text under its own terms (for example, on Gemini's free
tier Google may use it to improve its products); with a local AI it stays on your network.

Full details: [PRIVACY.md](PRIVACY.md).

## Legal notice

StoryBack is a personal reading tool. It only connects your reader with the AI service that **you** choose and
configure; it has no server and no terms of its own for the processing.

- **The AI service's conditions apply.** What happens to the text you send (storage, use to train models,
  usage limits, cost, availability) depends entirely on the service and plan you use and on its terms. Free
  tiers in particular may use what you send to improve their models. Read those terms before you use it.
- **Your use is your responsibility.** Which EPUBs you load, whether you are entitled to read them and to send
  their text to an AI service, and what you do with the recaps are up to each user. Sending a book's text to an
  AI service and sharing AI-generated summaries may be restricted by copyright law or by the book's license in
  your country. Use it only with books you are entitled to read, and keep the recaps for your personal use.

Recaps are generated by an AI model and may contain mistakes. StoryBack is not affiliated with PocketBook,
Google, OpenRouter or any AI provider.

## License

StoryBack is open source under the [MIT License](LICENSE). It includes
[miniz](https://github.com/richgel999/miniz) (MIT, see `third_party/miniz/LICENSE`).

---

## Building from source

Builds run on Linux or WSL2 with the official PocketBook **SDK B300 6.8** (setup notes in
[docs/BUILD.md](docs/BUILD.md)). From the repository root:

```bash
bash tools/build.sh        # ARM build: build/StoryBack.app
bash tools/test-epub.sh    # PC tests (the SQLite test needs libsqlite3-dev)
```

From Windows PowerShell, prefix the commands with `wsl -d Ubuntu-24.04 --`.

- `tools/build.sh` looks for the SDK in `~/.local/opt/pocketbook-sdk-b300-6.8`; set `POCKETBOOK_SDK_DIR` otherwise.
  It checks that the result is a 32-bit ARM softfp binary linked to `libinkview`, `libsqlite3` and `libcurl`.
- `tools/package-device-test.sh` builds, tests and stages the files to copy in `build/device-test/`.
- `tools/check-abi.sh <sysroot>` checks that the built app finds every library and symbol it needs in another
  SDK's sysroot (for example SDK-B288 for the monochrome models; see [docs/BUILD.md](docs/BUILD.md)).
- `python3 tools/make_icon.py` regenerates the launcher icon (`assets/launcher/`,
  `src/ui/inkview/storyback_icons.h`). The icons inside the app come from the reader's own theme.

### Libraries

| Library | Source | Used for |
|---|---|---|
| InkView (`libinkview`) | SDK / firmware | UI, fonts, covers, Wi-Fi |
| FreeType | SDK / firmware | Text rendering (InkView) |
| SQLite 3 | SDK / firmware | Reading a private read-only copy of the library database (`explorer-3.db`) |
| libcurl 7.82 (NSS) | SDK / firmware | HTTP(S) requests to your AI service |
| miniz 11.0.2 | bundled in `third_party/miniz` | Reading EPUB (ZIP) files |

Everything else (XML/XHTML and EPUB CFI parsing, JSON, UTF-8 handling) is plain C99 in this repository.

### Project layout

```
src/common/      shared utilities (buffer, UTF-8, text, clock, JSON, version)
src/epub/        EPUB analyzer: ZIP, XML, CFI, text before the position
src/position/    library database reader (read-only snapshot)
src/app/         verified session, cache, saved recaps, recap job, launcher registration
src/ai/          settings, Gemini and OpenAI-compatible request/response, libcurl transport
src/ui/inkview/  screens, recap layout, actions, header menu
src/main/        InkView entry point
src/tools/       PC tools (epub_probe, recap_probe)
tests/epub/      PC tests
tools/           build, packaging, icon and analysis scripts
docs/            ARCHITECTURE.md (end-to-end flow, technical decisions) and BUILD.md (SDK setup), in Spanish
```
