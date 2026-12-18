#ifndef PBR_RECAP_SESSION_H
#define PBR_RECAP_SESSION_H

#include <stddef.h>

#include "epub/pbr_epub.h"
#include "position/pbr_position_db.h"

/* Glue between the firmware position (explorer-3.db) and the EPUB analyzer.
 * No InkView: it can be driven from the on-device UI, a CLI or tests.
 *
 * Contract: report.ok is 1 only when the CFI was read from the database,
 * resolved and verified against the EPUB. Otherwise no text is exposed and
 * report.error says why. Nothing is ever inferred from percentages or pages. */

#define PBR_RECAP_MAX_TEXT (8u * 1024u * 1024u) /* hard cap on extracted text */

typedef struct {
  int ok;
  int from_cache;        /* 1: same book/position/file as last time, nothing re-read */
  char stage[16];        /* "position", "epub" or "done" */
  char error[200];       /* technical detail (logs, Technical details screen) */
  PbrPosStatus pos_status; /* why the position failed (PBR_POS_OK otherwise) */
  PbrStatus epub_status;   /* why the EPUB step failed (PBR_OK otherwise) */
  int have_book;
  PbrBookPosition book;
  int have_resolved;
  PbrResolved resolved;
  size_t spine_count;
  size_t text_bytes;     /* size of the text strictly before the position */
  size_t documents_read; /* no book text here: the report goes to extract.cache and recap.log */
  double db_ms, epub_ms;
} PbrRecapReport;

typedef struct {
  int valid;
  long book_id;
  char path[1024];
  char position[1024];
  long long file_size, file_mtime;
  PbrRecapReport report;
} PbrRecapSession;

void pbr_recap_session_init(PbrRecapSession *s);

/* Reads the current position and extracts the text read so far.
 * Returns 1 when report->ok, 0 otherwise. Skips re-processing the book when
 * book, EPUB file and position are unchanged since the last success. */
int pbr_recap_session_refresh(PbrRecapSession *s, const char *db_path, const char *tmp_base,
                              PbrRecapReport *report);

/* Phase 5: same as above for a book chosen from pbr_position_recent()
 * (the position is the one read from the database for that book). */
int pbr_recap_session_refresh_book(PbrRecapSession *s, const PbrBookPosition *book,
                                   PbrRecapReport *report);

/* Persistent cache, so that a later launch does not re-read the book when
 * book, EPUB file (size + mtime) and CFI are unchanged. Binary file tied to
 * this build (magic + version + struct size); anything unexpected is ignored
 * and the book is simply processed again. Only metadata is stored, never
 * book text (version 2 also held the last 700 bytes of the text read).
 * Bump PBR_RECAP_CACHE_VERSION whenever extraction semantics change. */
#define PBR_RECAP_CACHE_VERSION 3u

/* Returns 1 when a valid cache entry was loaded into `s`, 0 otherwise
 * (then `s` is left initialised and empty). A file that exists but is not a
 * valid cache of this build (corrupt, or an older version) is deleted. */
int pbr_recap_session_load(PbrRecapSession *s, const char *cache_path);
/* Atomic write (temp file + rename). Returns 1 on success. Only a session
 * with a successful report is saved. */
int pbr_recap_session_save(const PbrRecapSession *s, const char *cache_path);

/* Phase 4b: re-extracts the full text read so far for the last successful
 * refresh (same book, file size/mtime and CFI as s). Returns 1 and a
 * malloc'd NUL-terminated UTF-8 string in *text (free() it) or 0 with a
 * reason in err. Never returns text when the EPUB changed since the refresh. */
int pbr_recap_session_read_text(const PbrRecapSession *s, char **text, size_t *len, char *err,
                                size_t err_n);

/* For updating a recap made at an earlier position of the same book: given
 * `text`/`len` from pbr_recap_session_read_text(), extracts the text before
 * `earlier` from the same EPUB file and checks that it is an exact prefix of
 * `text`. Returns 1 and the offset where the newly read text starts (after
 * the line break or space that joins the two) in *from, with from < len.
 * Returns 0 when it cannot be proved (other or changed file, position that
 * cannot be resolved, not before the current one, not a prefix, nothing new):
 * then the caller makes a full recap instead. No text is kept. */
int pbr_recap_session_text_since(const PbrRecapSession *s, const char *earlier, const char *text, size_t len,
                                 size_t *from);

/* What went wrong and what the user can do, in plain words (for the screen);
 * "" when the report is ok. The technical detail stays in report->error. */
const char *pbr_recap_error_hint(const PbrRecapReport *r);

/* Human-readable multi-line report (UTF-8, English), written to recap.log. */
void pbr_recap_format(const PbrRecapReport *r, char *buf, size_t n);

#endif
