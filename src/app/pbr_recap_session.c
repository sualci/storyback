#include "app/pbr_recap_session.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "common/pbr_clock.h"
#include "common/pbr_i18n.h"
#include "common/pbr_text.h"

void pbr_recap_session_init(PbrRecapSession *s)
{
  memset(s, 0, sizeof *s);
}

static void set_error(PbrRecapReport *r, const char *stage, const char *what)
{
  r->ok = 0;
  snprintf(r->stage, sizeof r->stage, "%s", stage);
  snprintf(r->error, sizeof r->error, "%s", what);
}

/* Text strictly before `position` in the EPUB at `path` (the only extraction
 * used by the session, so refresh and read_text always agree).
 * *spine_count stays untouched when the EPUB cannot be opened, so callers
 * that pass 0 can tell an open failure from a position failure. */
static PbrStatus extract_before(const char *path, const char *position, size_t max_out, PbrExtractResult *x,
                                size_t *spine_count)
{
  PbrEpub *e = NULL;
  PbrExtractOptions o = pbr_extract_options_default();
  PbrStatus st = pbr_epub_open(path, &e);
  if (st != PBR_OK) return st;
  if (spine_count) *spine_count = pbr_epub_spine_count(e);
  o.max_output_bytes = max_out;
  st = pbr_epub_text_before(e, position, &o, x);
  pbr_epub_close(e);
  return st;
}

static int same_file(const PbrRecapSession *s, const struct stat *sb)
{
  return (long long)sb->st_size == s->file_size && (long long)sb->st_mtime == s->file_mtime;
}

/* The verified EPUB is still there, unchanged since the refresh. */
static int file_unchanged(const PbrRecapSession *s)
{
  struct stat sb;
  return stat(s->path, &sb) == 0 && same_file(s, &sb);
}

static int refresh_book(PbrRecapSession *s, const PbrBookPosition *bookp, PbrRecapReport *r);

int pbr_recap_session_refresh(PbrRecapSession *s, const char *db_path, const char *tmp_base,
                              PbrRecapReport *r)
{
  PbrBookPosition book;
  PbrPosStatus ps;
  double t0 = pbr_now_ms(), db_ms;
  int ok;

  memset(r, 0, sizeof *r);
  memset(&book, 0, sizeof book); /* not filled on argument errors */
  ps = pbr_position_current(db_path, tmp_base, &book);
  db_ms = pbr_now_ms() - t0;
  if (ps != PBR_POS_OK) {
    r->db_ms = db_ms;
    if (book.book_id || book.position[0]) {
      r->have_book = 1;
      r->book = book;
    }
    set_error(r, "position", pbr_position_status_string(ps));
    r->pos_status = ps;
    return 0;
  }
  ok = refresh_book(s, &book, r);
  r->db_ms = db_ms;
  if (ok && s->valid) s->report.db_ms = db_ms;
  return ok;
}

int pbr_recap_session_refresh_book(PbrRecapSession *s, const PbrBookPosition *book, PbrRecapReport *r)
{
  memset(r, 0, sizeof *r);
  if (!book || !book->path[0] || !book->position[0]) {
    if (book) {
      r->have_book = 1;
      r->book = *book;
    }
    set_error(r, "position", "book without a position or without an EPUB file");
    r->pos_status = book && book->position[0] ? PBR_POS_ERR_NO_FILE : PBR_POS_ERR_NO_POSITION;
    return 0;
  }
  return refresh_book(s, book, r);
}

static int refresh_book(PbrRecapSession *s, const PbrBookPosition *bookp, PbrRecapReport *r)
{
  PbrBookPosition book = *bookp;
  struct stat sb;
  PbrExtractResult x;
  PbrStatus st;
  double t1;

  r->have_book = 1;
  r->book = book;
  if (stat(book.path, &sb) != 0) {
    set_error(r, "epub", "cannot access the EPUB file");
    r->epub_status = PBR_ERR_IO;
    return 0;
  }

  if (s->valid && s->book_id == book.book_id && same_file(s, &sb) &&
      strcmp(s->path, book.path) == 0 && strcmp(s->position, book.position) == 0) {
    double db_ms = r->db_ms;
    *r = s->report;
    r->book = book; /* fresh timestamps/pages, same position */
    r->from_cache = 1;
    r->db_ms = db_ms;
    r->epub_ms = 0;
    return 1;
  }

  t1 = pbr_now_ms();
  st = extract_before(book.path, book.position, PBR_RECAP_MAX_TEXT, &x, &r->spine_count);
  r->epub_ms = pbr_now_ms() - t1;
  if (st != PBR_OK) {
    char msg[200];
    /* Opening failures are reported as-is; resolve/extract failures mean the
     * position cannot be trusted. */
    if (r->spine_count == 0)
      snprintf(msg, sizeof msg, "%s", pbr_status_string(st));
    else
      snprintf(msg, sizeof msg, "%s (the position cannot be verified)", pbr_status_string(st));
    set_error(r, "epub", msg);
    r->epub_status = st;
    return 0;
  }

  r->ok = 1;
  snprintf(r->stage, sizeof r->stage, "done");
  r->have_resolved = 1;
  r->resolved = x.position;
  r->text_bytes = x.length;
  r->documents_read = x.documents_read;
  pbr_extract_result_free(&x); /* only the size is kept: no book text, bounded memory */

  s->valid = 1;
  s->book_id = book.book_id;
  s->file_size = (long long)sb.st_size;
  s->file_mtime = (long long)sb.st_mtime;
  snprintf(s->path, sizeof s->path, "%s", book.path);
  snprintf(s->position, sizeof s->position, "%s", book.position);
  s->report = *r;
  return 1;
}

int pbr_recap_session_read_text(const PbrRecapSession *s, char **text, size_t *len, char *err,
                                size_t err_n)
{
  PbrExtractResult x;
  PbrStatus st;
  size_t spine_count = 0;

  *text = NULL;
  *len = 0;
  if (err_n) err[0] = 0;
  if (!s || !s->valid || !s->report.ok) {
    snprintf(err, err_n, "%s", pbr_tr(PBR_S_READ_NO_POSITION));
    return 0;
  }
  if (!file_unchanged(s)) {
    snprintf(err, err_n, "%s", pbr_tr(PBR_S_READ_EPUB_CHANGED));
    return 0;
  }
  st = extract_before(s->path, s->position, PBR_RECAP_MAX_TEXT, &x, &spine_count);
  if (st != PBR_OK) {
    if (spine_count == 0)
      snprintf(err, err_n, "%s", pbr_status_string(st));
    else
      snprintf(err, err_n, pbr_tr(PBR_S_READ_UNVERIFIED), pbr_status_string(st));
    return 0;
  }
  /* Same extraction as the verified refresh: the length must match. */
  if (x.length != s->report.text_bytes) {
    pbr_extract_result_free(&x);
    snprintf(err, err_n, "%s", pbr_tr(PBR_S_READ_MISMATCH));
    return 0;
  }
  *text = x.text; /* ownership moves to the caller */
  *len = x.length;
  return 1;
}

int pbr_recap_session_text_since(const PbrRecapSession *s, const char *earlier, const char *text, size_t len,
                                 size_t *from)
{
  PbrExtractResult x;
  size_t f;
  int ok;

  *from = 0;
  if (!s || !s->valid || !s->report.ok || !earlier || !earlier[0] || !text) return 0;
  if (strcmp(earlier, s->position) == 0) return 0; /* nothing new; skips opening the EPUB */
  if (!file_unchanged(s)) return 0;
  /* Capped at len: a longer extraction cannot be a prefix, so it stops early
   * instead of building text that would be thrown away. */
  if (extract_before(s->path, earlier, len, &x, NULL) != PBR_OK) return 0;
  /* The extraction of a position is a prefix of that of any later one (the
   * anti-spoiler sweep proves it per offset); anything else is refused. */
  ok = x.length < len && memcmp(x.text, text, x.length) == 0;
  f = x.length;
  pbr_extract_result_free(&x);
  if (!ok) return 0;
  while (f < len && (text[f] == '\n' || text[f] == ' ')) f++;
  *from = f;
  return f < len;
}

typedef struct {
  char magic[8];
  uint32_t version;
  uint32_t size;
} CacheHeader;

static const char CACHE_MAGIC[8] = {'P', 'B', 'R', 'C', 'A', 'P', '0', '1'};

int pbr_recap_session_load(PbrRecapSession *s, const char *cache_path)
{
  CacheHeader h;
  PbrRecapSession tmp;
  FILE *f;
  int ok;

  pbr_recap_session_init(s);
  if (!cache_path || !(f = fopen(cache_path, "rb"))) return 0;
  ok = fread(&h, sizeof h, 1, f) == 1 && memcmp(h.magic, CACHE_MAGIC, sizeof h.magic) == 0 &&
       h.version == PBR_RECAP_CACHE_VERSION && h.size == (uint32_t)sizeof tmp &&
       fread(&tmp, sizeof tmp, 1, f) == 1 && fgetc(f) == EOF;
  fclose(f);
  if (!ok || tmp.valid != 1 || tmp.report.ok != 1) {
    /* Useless here; an older version's file may also hold book text. */
    remove(cache_path);
    return 0;
  }
  /* Defensive termination of every string read from disk. */
  tmp.path[sizeof tmp.path - 1] = 0;
  tmp.position[sizeof tmp.position - 1] = 0;
  tmp.report.stage[sizeof tmp.report.stage - 1] = 0;
  tmp.report.error[sizeof tmp.report.error - 1] = 0;
  tmp.report.book.title[sizeof tmp.report.book.title - 1] = 0;
  tmp.report.book.author[sizeof tmp.report.book.author - 1] = 0;
  tmp.report.book.path[sizeof tmp.report.book.path - 1] = 0;
  tmp.report.book.position[sizeof tmp.report.book.position - 1] = 0;
  tmp.report.resolved.idref[sizeof tmp.report.resolved.idref - 1] = 0;
  tmp.report.resolved.href[sizeof tmp.report.resolved.href - 1] = 0;
  tmp.report.resolved.element_id[sizeof tmp.report.resolved.element_id - 1] = 0;
  *s = tmp;
  return 1;
}

int pbr_recap_session_save(const PbrRecapSession *s, const char *cache_path)
{
  CacheHeader h;
  char tmp_path[1100];
  FILE *f;
  int ok;

  if (!s || !cache_path || !s->valid || !s->report.ok) return 0;
  if (snprintf(tmp_path, sizeof tmp_path, "%s.tmp", cache_path) >= (int)sizeof tmp_path) return 0;
  memcpy(h.magic, CACHE_MAGIC, sizeof h.magic);
  h.version = PBR_RECAP_CACHE_VERSION;
  h.size = (uint32_t)sizeof *s;
  if (!(f = fopen(tmp_path, "wb"))) return 0;
  ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(s, sizeof *s, 1, f) == 1;
  ok = (fclose(f) == 0) && ok;
  if (!ok || rename(tmp_path, cache_path) != 0) {
    remove(tmp_path);
    return 0;
  }
  return 1;
}

const char *pbr_recap_error_hint(const PbrRecapReport *r)
{
  if (!r || r->ok) return "";
  switch (r->pos_status) {
    case PBR_POS_OK: break;
    case PBR_POS_ERR_NO_BOOK:
    case PBR_POS_ERR_NO_POSITION:
    case PBR_POS_ERR_NOT_EPUB_CFI:
    case PBR_POS_ERR_TOO_LONG:
      return pbr_tr(PBR_S_ERR_NO_POSITION);
    case PBR_POS_ERR_NOT_EPUB: return pbr_tr(PBR_S_ERR_NOT_EPUB);
    case PBR_POS_ERR_NO_FILE: return pbr_tr(PBR_S_ERR_NO_FILE);
    default: return pbr_tr(PBR_S_ERR_LIBRARY);
  }
  switch (r->epub_status) {
    case PBR_OK: break;
    case PBR_ERR_IO: return pbr_tr(PBR_S_ERR_EPUB_IO);
    case PBR_ERR_DRM: return pbr_tr(PBR_S_ERR_EPUB_DRM);
    case PBR_ERR_NOMEM: return pbr_tr(PBR_S_HINT_NO_MEMORY);
    case PBR_ERR_LIMIT:
    case PBR_ERR_ZIP:
    case PBR_ERR_ZIP_ENTRY:
    case PBR_ERR_CONTAINER:
    case PBR_ERR_OPF:
    case PBR_ERR_XML:
    case PBR_ERR_ENCODING:
      return pbr_tr(PBR_S_ERR_EPUB_FORMAT);
    default:
      return pbr_tr(PBR_S_ERR_POS_NOT_EXACT);
  }
  return pbr_tr(PBR_S_ERR_GENERIC);
}

static const char *precision_name(PbrPrecision p)
{
  switch (p) {
    case PBR_PRECISION_CHAPTER_START: return "chapter start";
    case PBR_PRECISION_ELEMENT: return "element";
    default: return "text";
  }
}

void pbr_recap_format(const PbrRecapReport *r, char *buf, size_t n)
{
  PbrText t;

  if (!pbr_text_init(&t, buf, n)) return;
  if (r->have_book) {
    if (r->book.title[0]) pbr_text_addf(&t, "Book: %s\n", r->book.title);
    if (r->book.path[0]) pbr_text_addf(&t, "Path: %s\n", r->book.path);
    pbr_text_addf(&t, "Position: %s\n", r->book.position[0] ? r->book.position : "(empty)");
  }
  if (!r->ok) {
    pbr_text_addf(&t, "\nERROR (%s): %s\nNo recap is created.\n", r->stage, r->error);
    return;
  }
  pbr_text_addf(&t, "XHTML: %s (spine %lu/%lu)\n", r->resolved.href,
                (unsigned long)r->resolved.spine_index + 1, (unsigned long)r->spine_count);
  if (r->resolved.precision == PBR_PRECISION_TEXT)
    pbr_text_addf(&t, "Offset: %lu/%lu UTF-16 (%s)\n", r->resolved.text_offset,
                  r->resolved.chunk_length, precision_name(r->resolved.precision));
  else
    pbr_text_addf(&t, "Precision: %s\n", precision_name(r->resolved.precision));
  pbr_text_addf(&t, "Extracted text: %lu bytes, %lu docs\n", (unsigned long)r->text_bytes,
                (unsigned long)r->documents_read);
  if (r->from_cache)
    pbr_text_addf(&t, "Unchanged: reused (db %.0f ms)\n", r->db_ms);
  else
    pbr_text_addf(&t, "Time: db %.0f ms, epub %.0f ms\n", r->db_ms, r->epub_ms);
}
