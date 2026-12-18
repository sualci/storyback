# Privacy

StoryBack runs entirely on your PocketBook. There is no StoryBack server, account, analytics or telemetry.

## What leaves the reader

Only when you tap **Create recap** (or **Try again**), and only after you have accepted the consent dialog
once, StoryBack sends one request to the **AI service you configured** in `config.txt` (by default the Google
Gemini API, `generativelanguage.googleapis.com`) over HTTPS, or over plain HTTP if you point `endpoint` at a server
on your own network:

- **Sent**: the text of the book that comes *before* your current reading position, up to `max_chars` bytes
  (500,000 by default, the most recent part), plus fixed instructions for the recap. With **Update recap**, when
  StoryBack can verify that the saved recap's position comes before yours in the same file, it sends that saved
  recap (which was itself made only from text you had read) plus only the text you have read since; otherwise it
  sends the text read as above. Your **API key**, if you set one, goes in a request header, as the service requires.
- **Not sent**: the book title, author, file name or path, anything after your position, your reading
  statistics, or any other file from the reader.

**Test AI connection** (in the menu) sends a request to the same server *without* your key and without any book
text, only to check that the connection works.

**Check for updates** (in the menu) asks GitHub (`api.github.com`) for the latest StoryBack release, and
**Install** downloads it from GitHub (`github.com` and its download servers). This happens only when you tap
them, never automatically. These requests carry no book text, no key and nothing about your books or settings;
like any web request they reveal your IP address to GitHub, and their User-Agent says `StoryBack/<version>`.
GitHub's [privacy statement](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement)
applies to them.

The service processes the request under the terms that apply to your key or plan (for Gemini:
[Gemini API terms](https://ai.google.dev/gemini-api/terms); on its free tier Google may use the content you send
to improve its products). With an AI running on your own computer the text never leaves your network. If any of
this is not acceptable for a book, do not create a recap for it. The consent you give is remembered for that
server (host and port) only: if you change it in `endpoint`, StoryBack asks again.

## What is stored on the reader

Everything is stored in `system/storyback/` on the reader's internal memory:

| File | Contents |
|---|---|
| `config.txt` | Your settings, including the **API key in plain text** |
| `consent` | The server you accepted sending text to |
| `recaps/<book id>.txt` | Saved recaps (the recap text, the reading position and page, never the book text). A recap is deleted automatically when its book is finished or removed from the reader |
| `extract.cache` | Position check cache of the last book checked: its id, title, author, file path, size and date, and the reading position; never the book text |
| `recap.log` | Last position check (technical): book title, file path, reading position and text size; never the book text |
| `recap_ai.log` | Request metadata: server, model, status, sizes and token counts. The key appears only masked (first and last 4 characters) |
| `launcher.log` | Result of registering the icon in the Applications menu |
| `update.log` | Update checks and installs: installed and latest version, result. Nothing personal |
| `update.zip.tmp` (and `applications/StoryBack.app.tmp`) | Only while an update installs; deleted afterwards |

Anyone with access to the reader's files (for example over USB) can read these files, including the API key.
To remove them, delete the `system/storyback` folder, or empty `api_key` in `config.txt` and use
**Delete saved recaps** in the app.

StoryBack also writes its icon to `applications/icons/` and its entry in `system/config/desktop/view.json`
(the firmware's Applications menu), keeping a backup of the original file. Installing an update replaces
`applications/StoryBack.app`.

## What StoryBack reads

To know which books you are reading and where you are, StoryBack reads a private, read-only copy of the
reader's library database (`system/explorer-3/explorer-3.db`) and the EPUB files of those books. The original
database is never modified, and the copy is deleted right after use.
