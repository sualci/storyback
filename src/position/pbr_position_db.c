#include "position/pbr_position_db.h"

#include <errno.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define CFI_PREFIX "pbr:/webkit?##epubcfi("
#define SNAPSHOT_TRIES 3

const char *pbr_position_status_string(PbrPosStatus s)
{
  switch (s) {
    case PBR_POS_OK: return "ok";
    case PBR_POS_ERR_ARG: return "invalid argument";
    case PBR_POS_ERR_TMP: return "could not create the temporary directory";
    case PBR_POS_ERR_COPY: return "could not read explorer-3.db";
    case PBR_POS_ERR_SNAPSHOT: return "inconsistent copy of the database";
    case PBR_POS_ERR_SCHEMA: return "unexpected database schema";
    case PBR_POS_ERR_NO_BOOK: return "no book has been opened yet";
    case PBR_POS_ERR_NO_POSITION: return "the current book has no saved position";
    case PBR_POS_ERR_NOT_EPUB_CFI: return "the saved position is not an EPUB CFI";
    case PBR_POS_ERR_TOO_LONG: return "the saved position is too long";
    case PBR_POS_ERR_NOT_EPUB: return "the current book is not an EPUB";
    case PBR_POS_ERR_NO_FILE: return "the EPUB file of the current book was not found";
    default: return "internal error";
  }
}

/* Plain byte copy: the source is only ever opened with fopen(..., "rb").
 * Returns 0 ok, 1 source missing, -1 error. */
static int copy_file(const char *src, const char *dst)
{
  char buf[16384];
  size_t n;
  FILE *in = fopen(src, "rb"), *out;
  if (!in) return errno == ENOENT ? 1 : -1;
  out = fopen(dst, "wb");
  if (!out) {
    fclose(in);
    return -1;
  }
  while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
    if (fwrite(buf, 1, n, out) != n) {
      fclose(in);
      fclose(out);
      return -1;
    }
  }
  if (ferror(in)) {
    fclose(in);
    fclose(out);
    return -1;
  }
  fclose(in);
  return fclose(out) == 0 ? 0 : -1;
}

static void remove_files(const char *dir)
{
  static const char *names[] = {"snap.db", "snap.db-wal", "snap.db-shm", "snap.db-journal"};
  char p[640];
  size_t i;
  for (i = 0; i < sizeof names / sizeof names[0]; i++) {
    snprintf(p, sizeof p, "%s/%s", dir, names[i]);
    unlink(p);
  }
}

static int quick_check_ok(sqlite3 *db)
{
  sqlite3_stmt *st = NULL;
  int ok = 0;
  if (sqlite3_prepare_v2(db, "PRAGMA quick_check(1)", -1, &st, NULL) != SQLITE_OK) return 0;
  if (sqlite3_step(st) == SQLITE_ROW) {
    const unsigned char *t = sqlite3_column_text(st, 0);
    ok = t && strcmp((const char *)t, "ok") == 0;
  }
  sqlite3_finalize(st);
  return ok;
}

static void copy_text(char *dst, size_t n, const unsigned char *src)
{
  snprintf(dst, n, "%s", src ? (const char *)src : "");
}

static int has_suffix_ci(const char *s, const char *suffix)
{
  size_t a = strlen(s), b = strlen(suffix);
  return a >= b && strcasecmp(s + a - b, suffix) == 0;
}

/* 1 if `table` has `column`. Used for columns not yet confirmed on a real
 * B300 database (files.ext, files.modification_time): their absence must not
 * break the lookup, which only relies on filename + folders.name. */
static int has_column(sqlite3 *db, const char *table, const char *column)
{
  char sql[128];
  sqlite3_stmt *st = NULL;
  int found = 0;
  snprintf(sql, sizeof sql, "PRAGMA table_info(%s)", table);
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) return 0;
  while (sqlite3_step(st) == SQLITE_ROW) {
    const unsigned char *name = sqlite3_column_text(st, 1);
    if (name && strcmp((const char *)name, column) == 0) {
      found = 1;
      break;
    }
  }
  sqlite3_finalize(st);
  return found;
}

/* The same book can have several file entries (copies in different folders);
 * the newest readable EPUB is used. The analyzer later verifies the CFI
 * against that file, so a wrong copy produces an error, never wrong text. */
static PbrPosStatus find_epub(sqlite3 *db, PbrBookPosition *out)
{
  sqlite3_stmt *st = NULL;
  int rc;
  char sql[320];
  int have_ext = has_column(db, "files", "ext");
  int have_mtime = has_column(db, "files", "modification_time");

  snprintf(sql, sizeof sql,
           "SELECT f.filename, d.name, %s FROM files f JOIN folders d ON d.id = f.folder_id "
           "WHERE f.book_id = ?1 ORDER BY %sf.id DESC",
           have_ext ? "f.ext" : "NULL", have_mtime ? "f.modification_time DESC, " : "");
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) return PBR_POS_ERR_SCHEMA;
  sqlite3_bind_int64(st, 1, out->book_id);
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    const char *file = (const char *)sqlite3_column_text(st, 0);
    const char *dir = (const char *)sqlite3_column_text(st, 1);
    const char *ext = (const char *)sqlite3_column_text(st, 2);
    char path[1024];
    if (!file || !dir) continue;
    if (!((ext && strcasecmp(ext, "epub") == 0) || has_suffix_ci(file, ".epub"))) continue;
    out->epub_candidates++;
    if (snprintf(path, sizeof path, "%s/%s", dir, file) >= (int)sizeof path) continue;
    if (access(path, R_OK) != 0) continue;
    if (out->epub_readable++ == 0) snprintf(out->path, sizeof out->path, "%s", path);
  }
  sqlite3_finalize(st);
  if (rc != SQLITE_DONE) return PBR_POS_ERR_SCHEMA;
  if (out->epub_candidates == 0) return PBR_POS_ERR_NOT_EPUB;
  if (out->epub_readable == 0) return PBR_POS_ERR_NO_FILE;
  return PBR_POS_OK;
}

/* Rows of books_settings, newest opentime first. title/author/completed are
 * optional columns (display / filtering only). */
static int prepare_books(sqlite3 *db, int limit, sqlite3_stmt **st)
{
  char sql[640];
  int have_impl = has_column(db, "books_impl", "id");
  int have_title = have_impl && has_column(db, "books_impl", "title");
  int have_author = have_impl && has_column(db, "books_impl", "author");
  int have_completed = has_column(db, "books_settings", "completed");
  snprintf(sql, sizeof sql,
           "SELECT s.bookid, s.profileid, s.position, s.cpage, s.npage, s.opentime, s.position_ts, "
           "%s, %s, %s FROM books_settings s %s "
           "WHERE s.opentime IS NOT NULL AND s.opentime > 0 "
           "ORDER BY s.opentime DESC, s.position_ts DESC LIMIT %d",
           have_title ? "b.title" : "NULL", have_author ? "b.author" : "NULL",
           have_completed ? "s.completed" : "0",
           (have_title || have_author) ? "LEFT JOIN books_impl b ON b.id = s.bookid" : "", limit);
  return sqlite3_prepare_v2(db, sql, -1, st, NULL) == SQLITE_OK;
}

/* Fills `out` from the current row and validates the position. */
static PbrPosStatus read_book_row(sqlite3 *db, sqlite3_stmt *st, PbrBookPosition *out)
{
  memset(out, 0, sizeof *out);
  out->book_id = (long)sqlite3_column_int64(st, 0);
  out->profile_id = (long)sqlite3_column_int64(st, 1);
  out->cpage = (long)sqlite3_column_int64(st, 3);
  out->npage = (long)sqlite3_column_int64(st, 4);
  out->opentime = sqlite3_column_int64(st, 5);
  out->position_ts = sqlite3_column_int64(st, 6);
  copy_text(out->title, sizeof out->title, sqlite3_column_text(st, 7));
  copy_text(out->author, sizeof out->author, sqlite3_column_text(st, 8));
  out->completed = sqlite3_column_int(st, 9) != 0;
  if (sqlite3_column_bytes(st, 2) >= (int)sizeof out->position)
    return PBR_POS_ERR_TOO_LONG; /* a truncated CFI could point elsewhere */
  copy_text(out->position, sizeof out->position, sqlite3_column_text(st, 2));
  if (!out->position[0]) return PBR_POS_ERR_NO_POSITION;
  if (strncmp(out->position, CFI_PREFIX, strlen(CFI_PREFIX)) != 0) return PBR_POS_ERR_NOT_EPUB_CFI;
  return find_epub(db, out);
}

static PbrPosStatus query_current(sqlite3 *db, void *ctx)
{
  PbrBookPosition *out = (PbrBookPosition *)ctx;
  sqlite3_stmt *st = NULL;
  PbrPosStatus ps;
  int rc;

  if (!prepare_books(db, 1, &st)) return PBR_POS_ERR_SCHEMA;
  rc = sqlite3_step(st);
  if (rc == SQLITE_DONE) {
    sqlite3_finalize(st);
    return PBR_POS_ERR_NO_BOOK;
  }
  if (rc != SQLITE_ROW) {
    sqlite3_finalize(st);
    return PBR_POS_ERR_SCHEMA;
  }
  ps = read_book_row(db, st, out);
  sqlite3_finalize(st);
  return ps;
}

typedef struct {
  PbrBookPosition *out;
  size_t max, count;
  const long *ids;       /* books whose state is wanted (may be NULL) */
  PbrBookState *states;
  size_t nids;
} RecentCtx;

/* Newest books_settings row of the book says "completed". `st` (NULL when
 * the column is missing) is prepared once by query_states(). */
static int book_finished(sqlite3_stmt *st, long id)
{
  if (!st) return 0;
  sqlite3_reset(st);
  sqlite3_bind_int64(st, 1, id);
  return sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) != 0;
}

/* GONE when the library lists no file for the book, or every file it lists is
 * missing while its folder exists. A missing folder (a card not mounted) or
 * any query problem keeps the book. `st` is prepared once by query_states(). */
static PbrBookState book_presence(sqlite3_stmt *st, long id)
{
  int rows = 0, deleted = 0, rc;
  if (!st) return PBR_BOOK_KEEP;
  sqlite3_reset(st);
  sqlite3_bind_int64(st, 1, id);
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    const char *file = (const char *)sqlite3_column_text(st, 0);
    const char *dir = (const char *)sqlite3_column_text(st, 1);
    char path[1024];
    rows++;
    if (!file || !dir || snprintf(path, sizeof path, "%s/%s", dir, file) >= (int)sizeof path) continue;
    if (access(path, F_OK) != 0 && errno == ENOENT && access(dir, F_OK) == 0) deleted++;
  }
  if (rc != SQLITE_DONE) return PBR_BOOK_KEEP;
  return rows == 0 || deleted == rows ? PBR_BOOK_GONE : PBR_BOOK_KEEP;
}

static int is_listed(const RecentCtx *rc, long id)
{
  size_t i;
  for (i = 0; i < rc->count; i++)
    if (rc->out[i].book_id == id) return 1;
  return 0;
}

static void query_states(sqlite3 *db, RecentCtx *rc)
{
  sqlite3_stmt *finished = NULL, *files = NULL;
  size_t i;
  if (rc->nids == 0) return;
  if (has_column(db, "books_settings", "completed") &&
      sqlite3_prepare_v2(db,
                         "SELECT completed FROM books_settings WHERE bookid = ?1 "
                         "ORDER BY opentime DESC, position_ts DESC LIMIT 1",
                         -1, &finished, NULL) != SQLITE_OK)
    finished = NULL;
  if (sqlite3_prepare_v2(db,
                         "SELECT f.filename, d.name FROM files f JOIN folders d ON d.id = f.folder_id "
                         "WHERE f.book_id = ?1",
                         -1, &files, NULL) != SQLITE_OK)
    files = NULL;
  for (i = 0; i < rc->nids; i++) {
    const long id = rc->ids[i];
    /* A listed book is unfinished and has a readable EPUB: nothing to ask. */
    if (is_listed(rc, id)) rc->states[i] = PBR_BOOK_KEEP;
    else rc->states[i] = book_finished(finished, id) ? PBR_BOOK_FINISHED : book_presence(files, id);
  }
  sqlite3_finalize(finished);
  sqlite3_finalize(files);
}

/* Rows scanned at most: one per (book, profile); plenty for a home list. */
#define RECENT_SCAN_ROWS 300

static PbrPosStatus query_recent(sqlite3 *db, void *ctx)
{
  RecentCtx *rc = (RecentCtx *)ctx;
  sqlite3_stmt *st = NULL;
  long seen[RECENT_SCAN_ROWS];
  size_t nseen = 0, i;
  int step = SQLITE_DONE;

  rc->count = 0;
  if (!prepare_books(db, RECENT_SCAN_ROWS, &st)) return PBR_POS_ERR_SCHEMA;
  while (rc->count < rc->max && (step = sqlite3_step(st)) == SQLITE_ROW) {
    long id = (long)sqlite3_column_int64(st, 0);
    int dup = 0;
    for (i = 0; i < nseen; i++)
      if (seen[i] == id) dup = 1;
    /* Only the newest row of a book (any profile) counts, even if unusable. */
    if (dup) continue;
    if (nseen < RECENT_SCAN_ROWS) seen[nseen++] = id;
    if (read_book_row(db, st, &rc->out[rc->count]) != PBR_POS_OK || rc->out[rc->count].completed)
      continue; /* PDF, comic, finished, missing file...: not listed */
    if (rc->out[rc->count].npage > 0 && rc->out[rc->count].cpage < PBR_POSITION_MIN_PAGES)
      continue; /* barely opened (cpage is 0-based: pages already read) */
    rc->count++;
  }
  sqlite3_finalize(st);
  if (step != SQLITE_ROW && step != SQLITE_DONE) return PBR_POS_ERR_SCHEMA;
  if (rc->count < rc->max) memset(&rc->out[rc->count], 0, sizeof rc->out[rc->count]);
  query_states(db, rc);
  return PBR_POS_OK;
}

typedef PbrPosStatus (*QueryFn)(sqlite3 *db, void *ctx);

/* Private snapshot of explorer-3.db (+ WAL), consistency check, query. */
static PbrPosStatus with_snapshot(const char *db_path, const char *tmp_base, QueryFn fn, void *ctx,
                                  void (*reset)(void *ctx))
{
  char dir[512], snap[600], wal_src[1100], wal_dst[600];
  PbrPosStatus ps = PBR_POS_ERR_INTERNAL;
  int attempt;

  snprintf(dir, sizeof dir, "%s/pbr_snap_XXXXXX", tmp_base ? tmp_base : "/tmp");
  if (!mkdtemp(dir)) return PBR_POS_ERR_TMP;
  snprintf(snap, sizeof snap, "%s/snap.db", dir);
  snprintf(wal_dst, sizeof wal_dst, "%s/snap.db-wal", dir);
  snprintf(wal_src, sizeof wal_src, "%s-wal", db_path);

  for (attempt = 0; attempt < SNAPSHOT_TRIES; attempt++) {
    sqlite3 *db = NULL;
    reset(ctx);
    remove_files(dir);
    /* Main file first, then its WAL; a copy torn by a concurrent checkpoint is
     * rejected by quick_check below and retried. */
    if (copy_file(db_path, snap) != 0 || copy_file(wal_src, wal_dst) < 0) {
      ps = PBR_POS_ERR_COPY;
      break;
    }
    if (sqlite3_open_v2(snap, &db, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK) {
      if (db) sqlite3_close(db);
      ps = PBR_POS_ERR_SNAPSHOT;
      continue;
    }
    sqlite3_busy_timeout(db, 200);
    sqlite3_exec(db, "PRAGMA query_only=ON", NULL, NULL, NULL);
    if (!quick_check_ok(db)) {
      sqlite3_close(db);
      ps = PBR_POS_ERR_SNAPSHOT;
      continue;
    }
    ps = fn(db, ctx);
    sqlite3_close(db);
    break;
  }
  remove_files(dir);
  rmdir(dir);
  return ps;
}

static void reset_book(void *ctx) { memset(ctx, 0, sizeof(PbrBookPosition)); }

static void reset_recent(void *ctx)
{
  RecentCtx *rc = (RecentCtx *)ctx;
  size_t i;
  rc->count = 0;
  for (i = 0; i < rc->nids; i++) rc->states[i] = PBR_BOOK_KEEP;
}

PbrPosStatus pbr_position_recent_states(const char *db_path, const char *tmp_base, PbrBookPosition *out,
                                        size_t max, size_t *count, const long *ids, PbrBookState *states,
                                        size_t nids)
{
  RecentCtx rc;
  PbrPosStatus ps;
  if (count) *count = 0;
  if (!db_path || !out || !count || max == 0 || (nids && (!ids || !states))) return PBR_POS_ERR_ARG;
  rc.out = out;
  rc.max = max;
  rc.ids = ids;
  rc.states = states;
  rc.nids = nids;
  /* Every book is kept unless the query says otherwise. with_snapshot()
   * resets again before each attempt, and states are only set on success. */
  reset_recent(&rc);
  ps = with_snapshot(db_path, tmp_base, query_recent, &rc, reset_recent);
  *count = ps == PBR_POS_OK ? rc.count : 0;
  return ps;
}

PbrPosStatus pbr_position_recent(const char *db_path, const char *tmp_base, PbrBookPosition *out,
                                 size_t max, size_t *count)
{
  return pbr_position_recent_states(db_path, tmp_base, out, max, count, NULL, NULL, 0);
}

int pbr_position_percent(const PbrBookPosition *b)
{
  long p;
  if (!b || b->npage <= 0 || b->cpage < 0) return -1;
  p = ((b->cpage + 1) * 100L) / b->npage; /* cpage is 0-based */
  return p > 100 ? 100 : (int)p;
}

PbrPosStatus pbr_position_current(const char *db_path, const char *tmp_base, PbrBookPosition *out)
{
  PbrPosStatus ps;

  if (!db_path || !out) return PBR_POS_ERR_ARG;
  memset(out, 0, sizeof *out);
  ps = with_snapshot(db_path, tmp_base, query_current, out, reset_book);
  if (ps == PBR_POS_ERR_COPY || ps == PBR_POS_ERR_SNAPSHOT || ps == PBR_POS_ERR_SCHEMA ||
      ps == PBR_POS_ERR_NO_BOOK) {
    memset(out, 0, sizeof *out);
  }
  return ps;
}
