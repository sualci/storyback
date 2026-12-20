# Changelog

All notable changes to StoryBack are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/). The version shown in the app comes from `src/common/pbr_version.h`.

## [Unreleased]

## [1.2.0] - 2026-12-20

Coming from 1.1.0 or later, install it from **Menu > Check for updates**.

### Added

- **Cancel** a recap while it is being created: on the book's page, below the progress message (or **Cancel
  update** at the top of an earlier recap that is being updated). The request to the AI service stops within
  about a second, nothing is saved, and the page shows again what it showed before. If the answer had already
  arrived, it is discarded too. `recap_ai.log` records "cancelled by the user".
- The app is now also in **German, French, Italian and Polish**. It follows the reader's language as before, or
  choose one with `language=de`, `fr`, `it` or `pl` in `config.txt`. The recap itself is still written in the
  language of the book.

### Changed

- **Update recap** now sends your saved recap and only the text you have read since it, instead of everything
  read so far. It is faster, uses less of your AI quota, and in long books the recap keeps the story from the
  beginning (before, only the most recent `max_chars` of text were sent). StoryBack first checks that the text
  up to the saved recap's position is exactly the start of the text up to yours; if it cannot, or you have read
  more than `max_chars` since, it makes a full recap as before. The note at the end of the recap says which one
  it is.
- On colour readers (such as the Verse Pro Color) book covers are shown in colour, in the list and on the book's
  page. Black-and-white readers show them in grey as before.
- On colour readers the app name on the start screen is shown in colour: "Story" in orange and "Back" in dark
  yellow. The name at the top of the screen stays black, and black-and-white readers show it in black as before.

### Fixed

- After pulling down the reader's status bar, or after its Wi-Fi window (for example when Wi-Fi was off and the
  recap could not be created), the app reloaded and went back to the list. It now stays on the screen you were
  on. It still starts over from the list when you come back after reading or opening a book.

## [1.1.0] - 2026-12-09

Coming from 1.0.0, install this version by hand (copy `StoryBack.app` as in the README); from now on, later
versions can be installed from **Menu > Check for updates**.

### Added

- **Menu > Check for updates**: shows your version and the latest one published on GitHub. If a newer one
  exists, **Install** downloads the release's `.zip` over Wi-Fi, checks its size and the SHA-256 checksum that
  GitHub publishes for it, takes `StoryBack.app` out of it, checks that it is a PocketBook app, and only then
  replaces `StoryBack.app`; if anything fails, the installed version is kept. The new version starts once you
  close StoryBack (the app offers to close itself). It only runs when you tap it, and sends nothing about you or
  your books (see PRIVACY.md). Result in `system/storyback/update.log`.
- `tools/package-release.sh` stages the release ZIP (`StoryBack-vX.Y.Z.app.zip`, with `StoryBack.app` inside),
  the one file every release must carry.

### Changed

- Less flashing: opening a book, going back to the list, refreshing it and closing menus or dialogs now repaint
  without the black e-ink flash. The screen only flashes when StoryBack opens or comes back from another app,
  and when dark mode is switched.

## [1.0.0] - 2026-12-08

First release.

### Added

- **In progress** list of the EPUB books you have started and not finished (at least 5 pages read; up to the 30
  most recently opened), with cover, title, author, progress and saved-recap mark, from a read-only copy of the
  reader's library database. The list
  scrolls vertically: the top of the next book peeks out at the bottom of the screen, and square, see-through
  buttons in the bottom corners (up on the left, down on the right) appear when there are more books that way.
- Book screen with the book data and, below it, the saved recap of the current position, the button to create
  it, or the last error with a retry button.
- Recaps are created in the background: the book's page stays on screen (also after connecting to Wi-Fi) and
  shows, below the book, what is being done and "(Running in the background)"; the list shows "Creating
  recap..." on that book, and you can go back to it or open other books meanwhile (one recap at a time). A notice tells you when the recap is ready, or why it failed, if you are on
  another screen. Leaving the app while a recap is being created asks first.
- Spoiler-free recaps: only the text before the verified reading position (EPUB CFI) is sent; if the position
  cannot be verified, nothing is sent. Recaps are written in the language of the book.
- Bring your own AI: `config.txt` chooses the service (`provider=gemini` or `provider=openai` for
  OpenAI-compatible services and local AIs such as Ollama or LM Studio), `endpoint`, `model` and `api_key`
  (optional for local servers). **Menu > AI settings** explains where to edit it; **Test AI connection** is in
  the main menu.
- Saved recaps per book, shown offline. After you read further the last recap is still shown, with the page it
  reaches and an **Update recap** button (never when you went back before it, to avoid spoilers). Recaps of
  books you finish or remove from the reader are deleted automatically; **Delete saved recaps** in the menu
  deletes them all.
- Consent dialog before the first text is sent, remembered per server.
- No book text is stored on the reader: the position check cache (`extract.cache`) and `recap.log` keep only
  metadata.
- Clear error messages for Wi-Fi, API key, quota, connection, unsupported or DRM-protected EPUBs and
  unverifiable positions.
- Firmware status bar and app header (home or back, title, menu, refresh) on every screen.
- Custom icon and title in the Applications menu (`view.json`, with backup). The icon is installed in the size of
  the other apps' icons on each model, so its name lines up with theirs.
- Start screen with the app logo and name while the book list loads. The list is loaded again every time you
  come back to the app, so it shows what you have read meanwhile.
- Every icon in the app (back, home, menu, refresh and the page and list arrows) comes from the reader's own
  theme, so it matches the rest of the system. The list's scroll arrows and the recap's page arrows are small,
  thin chevrons. The header shows only the buttons each screen needs, with no gaps:
  home, refresh and menu on the list; back and menu on the book screen. A touched icon turns white on a
  black circle until its action runs, so you can see the tap was registered.
- Follows the reader's dark mode: light text on a dark background, with the covers still shown normally.
- The interface scales to the screen of each model (fonts, margins, rows and buttons keep their proportions),
  so it also fits 6" 758×1024 readers such as the Verse. Tested only on the Verse Pro Color.
- EPUB support for UTF-8, UTF-16 and Latin-1/Windows-1252 documents.
- User interface in English and Spanish: it follows the reader's language (English if unsupported), or
  `language=en` / `language=es` in `config.txt`. README, privacy notes and MIT license.
