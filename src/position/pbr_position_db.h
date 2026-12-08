#ifndef PBR_POSITION_DB_H
#define PBR_POSITION_DB_H

#include <stddef.h>

/* Reads the reading position of the most recently opened book from the
 * firmware database (explorer-3.db). No InkView, no UI.
 *
 * Safety: the original database is never opened by SQLite. Its bytes (and its
 * -wal file, if any) are copied with plain read-only file I/O into a private
 * temporary directory and the queries run on that copy, so the firmware files
 * are never written, locked, checkpointed or recovered by this code.
 *
 * The "current book" is the books_settings row with the greatest opentime.
 * If that book has no usable EPUB CFI the call fails; it never falls back to
 * another book and never derives a position from cpage/npage. */

typedef enum {
  PBR_POS_OK = 0,
  PBR_POS_ERR_ARG,
  PBR_POS_ERR_TMP,         /* cannot create the temporary directory */
  PBR_POS_ERR_COPY,        /* cannot read the database */
  PBR_POS_ERR_SNAPSHOT,    /* the copy is not a consistent database */
  PBR_POS_ERR_SCHEMA,      /* expected tables/columns missing */
  PBR_POS_ERR_NO_BOOK,     /* no book has ever been opened */
  PBR_POS_ERR_NO_POSITION, /* current book has an empty position */
  PBR_POS_ERR_NOT_EPUB_CFI,/* position is not pbr:/webkit?##epubcfi(...) */
  PBR_POS_ERR_TOO_LONG,    /* position does not fit the buffer (never truncated) */
  PBR_POS_ERR_NOT_EPUB,    /* current book has no .epub file entry */
  PBR_POS_ERR_NO_FILE,     /* EPUB entries exist but none is readable */
  PBR_POS_ERR_INTERNAL
} PbrPosStatus;

typedef struct {
  long book_id;
  long profile_id;
  char title[256];
  char author[256];        /* books_impl.author when present, display only */
  int completed;           /* books_settings.completed when present */
  char position[1024];     /* raw books_settings.position */
  long cpage, npage;       /* informational only, never used as a position */
  long long opentime, position_ts;
  char path[1024];         /* readable EPUB chosen for this book */
  int epub_candidates;     /* EPUB file entries of the book */
  int epub_readable;       /* how many of them exist on disk */
} PbrBookPosition;

/* `tmp_base` is a writable directory for the private copy (e.g. "/tmp");
 * NULL means "/tmp". Book fields found before a failure are kept in `out`
 * (useful for diagnostics); on early failures `out` is zeroed. */
PbrPosStatus pbr_position_current(const char *db_path, const char *tmp_base,
                                  PbrBookPosition *out);

/* Phase 5: books "in progress" for the home list. Same snapshot rules as
 * pbr_position_current(). Walks books_settings by opentime (newest first),
 * one entry per book, and keeps only books that are not completed, have an
 * EPUB CFI position, a readable EPUB file and at least PBR_POSITION_MIN_PAGES
 * pages read, i.e. pages before the current one (books whose page count is
 * unknown are kept), up to `max` entries. Pages are display-only figures,
 * used here just to leave out books that were barely opened.
 * Returns PBR_POS_OK (possibly with *count == 0) or a database error. */
#define PBR_POSITION_MIN_PAGES 5
PbrPosStatus pbr_position_recent(const char *db_path, const char *tmp_base, PbrBookPosition *out,
                                 size_t max, size_t *count);

/* What became of a book that has data of ours (a saved recap). */
typedef enum {
  PBR_BOOK_KEEP = 0,  /* still in the library, or its state is not clear */
  PBR_BOOK_FINISHED,  /* marked as finished (books_settings.completed) */
  PBR_BOOK_GONE       /* no longer in the library, or its file was deleted */
} PbrBookState;

/* pbr_position_recent() plus, from the same snapshot, the state of each of
 * the `nids` books in `ids` (written to `states`). A book counts as GONE only
 * when the database has no file for it, or when every file it lists is missing
 * from a folder that still exists (a card that is not mounted keeps it). */
PbrPosStatus pbr_position_recent_states(const char *db_path, const char *tmp_base, PbrBookPosition *out,
                                        size_t max, size_t *count, const long *ids, PbrBookState *states,
                                        size_t nids);

/* Reading progress 0..100 from cpage/npage (display only), -1 if unknown. */
int pbr_position_percent(const PbrBookPosition *b);

const char *pbr_position_status_string(PbrPosStatus s);

#endif
