<p align="center">
  <img src="docs/images/logo.png" alt="StoryBack logo" width="128">
</p>

<h1 align="center">StoryBack</h1>

<p align="center">
  <b>Where was I? Pick up where your story left off.</b><br>
  Recover the context of your book and get back to reading, without getting lost or getting spoiled.
</p>

<p align="center">
  <a href="https://github.com/sualci/storyback/releases/latest"><img src="https://img.shields.io/github/v/release/sualci/storyback?label=version&color=333" alt="Latest version"></a>
  <img src="https://img.shields.io/badge/PocketBook-firmware%206.8%2B-333" alt="PocketBook, firmware 6.8 or later">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-333" alt="MIT license"></a>
</p>

<p align="center">
  <img src="docs/images/recap-summary.png" alt="StoryBack showing a recap of The Adventures of Tom Sawyer up to page 72" width="360">
</p>

**StoryBack** is a native app for PocketBook e-readers that helps you get back into a book you left half-read.
It asks the AI of your choice for a recap of **what you have read up to your exact position**, and nothing
after it, so the recap cannot spoil what comes next. The app is available in English, Spanish, German, French,
Italian and Polish.

Version 1.1.0 — see [CHANGELOG.md](CHANGELOG.md).

## How it works

<table>
  <tr>
    <th width="33%">1. Pick a book</th>
    <th width="33%">2. Only what you've read</th>
    <th width="33%">3. Get your recap</th>
  </tr>
  <tr valign="top">
    <td>Choose one of the books you have started.</td>
    <td>StoryBack takes the text up to your exact reading position. Nothing after it.</td>
    <td>Your AI sums it up: the plot so far, the main characters and the scene where you stopped.</td>
  </tr>
  <tr>
    <td><img src="docs/images/books-in-progress.png" alt="List of books in progress, with cover and progress"></td>
    <td><img src="docs/images/create-recap.png" alt="Book screen with the Create recap button"></td>
    <td><img src="docs/images/recap-where-you-left-off.png" alt="Recap with the characters and where you left off"></td>
  </tr>
</table>

## Screenshots

<table>
  <tr>
    <th>In the Applications menu</th>
    <th>Created in the background</th>
  </tr>
  <tr>
    <td><img src="docs/images/applications-menu.png" alt="StoryBack with its own icon in the reader's Applications menu" width="280"></td>
    <td><img src="docs/images/creating-recap.png" alt="A recap being created while you keep using the reader" width="280"></td>
  </tr>
</table>

## Why StoryBack

- **No spoilers.** Only what you have already read is sent, cut at the exact position saved by the reader.
  If that position cannot be verified, nothing is sent.
- **In the language of the book.** The recap is written in the book's own language.
- **Your AI, your choice.** Google Gemini (free tier), any OpenAI-compatible service, or your own AI at home
  (Ollama, LM Studio...).
- **No server, no account, no telemetry.** Everything happens between your reader and your AI.
- **Saved recaps.** Read them again offline, and update them with one tap after you read further: only what you
  have read since is sent, together with the saved recap.

## Installation

> **You need** a PocketBook with firmware 6.8 or later, Wi-Fi and an AI service. StoryBack is developed and
> tested on the **PocketBook Verse Pro Color**. Other models (Verse, Verse Lite, Verse Pro...) should work too,
> but have not been tried on a real device.

1. **Download** the `.zip` of the latest release from
   [Releases](https://github.com/sualci/storyback/releases/latest) (for example `StoryBack-v1.1.0.app.zip`),
   unzip it and take the `StoryBack.app` inside.
2. **Copy it to the reader.** Connect the PocketBook to your computer with USB, accept the data-transfer prompt
   on the reader, and copy `StoryBack.app` into its `applications` folder.
3. **Set up your AI.** Create your own key, for example a free Gemini key at
   [aistudio.google.com/apikey](https://aistudio.google.com/apikey), and paste it after `api_key=` in the file
   `system/storyback/config.txt` on the reader:

   ```
   provider=gemini
   api_key=YOUR_KEY
   model=gemini-flash-latest
   ```

   No `config.txt` yet? Take [`tools/config.example.txt`](tools/config.example.txt), rename it to `config.txt`
   and copy it to `system/storyback/` (create the `storyback` folder if needed). Or open StoryBack, tap
   **Menu > AI settings** and it creates the file for you.
4. **Eject** the reader safely.
5. **Open StoryBack** from the Applications menu. After you open it once and restart the reader, it shows its
   own icon and name there, next to your other apps.

Other AI services and every option: see [Configuration](#configuration).

<details>
<summary>Uninstall</summary>

Delete `applications/StoryBack.app`, `applications/icons/storyback*.bmp`, the `system/storyback` folder and the
`U_storyback` entry of `system/config/desktop/view.json` (StoryBack saved the original as
`view.json.storyback-backup`).

</details>

## Configuration

StoryBack has no settings screen for the AI: typing a token on an e-ink keyboard is awkward, so everything is
in one text file on the reader, **`system/storyback/config.txt`** (on the reader itself:
`/mnt/ext1/system/storyback/config.txt`). Edit it with any plain-text editor (Notepad, TextEdit...).
Lines are `key=value`; lines starting with `#` are ignored. Your key is never written to the logs.
[`tools/config.example.txt`](tools/config.example.txt) lists every setting with comments.

### Other AI services

**Google Gemini** (free tier, with daily limits) is set up as in [Installation](#installation): sign in at
[aistudio.google.com/apikey](https://aistudio.google.com/apikey) and choose **Create API key**.

<details>
<summary><b>OpenRouter</b> (free models)</summary>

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

</details>

<details>
<summary><b>Any OpenAI-compatible service, or your own AI at home</b></summary>

`provider=openai` works with any OpenAI-compatible service (OpenAI, Groq, LM Studio, llama.cpp...): set
`endpoint` to its base URL. For your own AI at home, use `http://` and your computer's address; no key is
needed:

```
provider=openai
endpoint=http://192.168.1.50:11434/v1
model=llama3.1:8b
```

</details>

Whichever service you choose, its own terms apply to what you send (see [Legal notice](#legal-notice)).

### All settings

| Key | Default | Meaning |
|---|---|---|
| `provider` | `gemini` | `gemini` or `openai` (OpenAI-compatible) |
| `endpoint` | Gemini / OpenAI URL | Base URL of the service (`https://`, or `http://` for a local server) |
| `api_key` | none | Access token. Optional for local servers |
| `model` | `gemini-flash-latest` | Model name. The default always points to Google's current Flash model; write a version (e.g. `gemini-3.5-flash`) to pin it. Required with `provider=openai` |
| `language` | `auto` | App language: `en`, `es`, `de`, `fr`, `it`, `pl` or `auto` (the reader's language; English if unsupported) |
| `max_chars` | `500000` | Bytes of read text sent at most (only the most recent part, about 80,000 words). Lower it for small local models |
| `timeout` | `90` | Seconds per attempt |
| `attempts` | `2` | Attempts for temporary errors |
| `ca_file` | none | Root certificate file, only if the secure connection to the AI service fails (not used for updates) |

**Menu > Test AI connection** checks Wi-Fi and that the configured server answers (it sends no key and no text).

## Usage

1. The start screen lists the books you have started and not finished (at least 5 pages read), up to the 30 most
   recently opened. Tap the refresh button (top right) to reload it.
2. Tap a book, then **Create recap**. The first time, StoryBack asks for your consent to send the text to your
   AI service.
3. Turn the recap's pages with the arrows, the page keys, or by tapping the left or right half of the text.
   The recap is saved until you finish the book or remove it; after you read further, **Update recap** brings it
   up to date by sending the saved recap and only the text read since (a full recap when that cannot be verified,
   or when you have read more than `max_chars` since).

The menu also has **Delete saved recaps**, **Check for updates** and **About**. StoryBack reads UTF-8, UTF-16
and Latin-1 EPUBs, and follows the reader's dark mode.

If something fails, the screen says why and what to do (no Wi-Fi, invalid key, quota, unsupported EPUB...).
The logs `system/storyback/recap.log`, `recap_ai.log`, `update.log` and `launcher.log` help with problems; they
never contain the API key or the book text.

## Updates

**Menu > Check for updates** connects to Wi-Fi and asks GitHub for the latest release of StoryBack. It tells you
which version you have and which one is the latest. If a newer one exists, **Install** downloads the release's
`.zip` over Wi-Fi, checks it (size and the SHA-256 checksum GitHub publishes for it), takes `StoryBack.app` out of
it, checks that it is a PocketBook app and only then replaces `applications/StoryBack.app`. If anything fails,
your installed version stays as it was. The new version starts once you close StoryBack: tap **Close** when it
offers it, or exit StoryBack later (the Home button only sends it to the background). Your settings and saved
recaps are kept.

StoryBack never checks for updates by itself. You can also update by hand: download the `.zip` from the
[releases page](https://github.com/sualci/storyback/releases), unzip it and copy `StoryBack.app` over the old one.

## Privacy

When you create a recap, StoryBack sends **the text of the book that you have already read** (up to `max_chars`,
the most recent part) to the AI service you configured, with your token. It does not send the title, the
author, the file name or anything after your position. Nothing else leaves the reader: no analytics, no
telemetry, no StoryBack server. **Check for updates** contacts GitHub only when you tap it, and sends nothing
about you or your books. The service processes the text under its own terms (for example, on Gemini's free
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
- `tools/package-release.sh` builds, tests and stages in `build/release/` the ZIP every GitHub release must
  carry (`StoryBack-vX.Y.Z.app.zip`, with `StoryBack.app` inside); in-app updates download it and check it
  against the SHA-256 that GitHub shows for the asset.
- `tools/check-abi.sh <sysroot>` checks that the built app finds every library and symbol it needs in another
  SDK's sysroot (for example SDK-B288 for the monochrome models; see [docs/BUILD.md](docs/BUILD.md)).
- `python3 tools/make_icon.py` regenerates the launcher icon (`assets/launcher/`,
  `src/ui/inkview/storyback_icons.h`) and the README logo (`docs/images/logo.png`). The icons inside the app come
  from the reader's own theme.

<details>
<summary><b>Libraries</b></summary>

| Library | Source | Used for |
|---|---|---|
| InkView (`libinkview`) | SDK / firmware | UI, fonts, covers, Wi-Fi |
| FreeType | SDK / firmware | Text rendering (InkView) |
| SQLite 3 | SDK / firmware | Reading a private read-only copy of the library database (`explorer-3.db`) |
| libcurl 7.82 (NSS) | SDK / firmware | HTTP(S) requests to your AI service and to GitHub (updates) |
| miniz 11.0.2 | bundled in `third_party/miniz` | Reading EPUB (ZIP) files |

Everything else (XML/XHTML and EPUB CFI parsing, JSON, UTF-8 handling) is plain C99 in this repository.

</details>

<details>
<summary><b>Project layout</b></summary>

```
src/common/      shared utilities (buffer, UTF-8, text, clock, JSON, SHA-256, version)
src/epub/        EPUB analyzer: ZIP, XML, CFI, text before the position
src/position/    library database reader (read-only snapshot)
src/app/         verified session, cache, saved recaps, recap job, launcher registration, updates
src/ai/          settings, Gemini and OpenAI-compatible request/response, libcurl transport
src/ui/inkview/  screens, recap layout, actions, header menu
src/main/        InkView entry point
src/tools/       PC tools (epub_probe, recap_probe)
tests/epub/      PC tests
tools/           build, packaging, icon and analysis scripts
docs/            ARCHITECTURE.md (end-to-end flow, technical decisions) and BUILD.md (SDK setup), in Spanish;
                 images/ holds the README screenshots and logo
```

</details>
