/* Host tests for Phase 4: firmware position lookup (src/position) and the
 * position -> EPUB text glue (src/app). Each case builds a synthetic
 * explorer-3.db with SQLite and an EPUB with miniz, so no device data is
 * needed. The schema follows Better Stats plus what was seen on the B300
 * (books_settings.position with a pbr:/webkit?##epubcfi(...) value). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "../../third_party/miniz/miniz.h"
#include "app/pbr_recap_session.h"
#include "app/pbr_recap_store.h"
#include "position/pbr_position_db.h"

static int g_checks = 0;
static int g_failures = 0;
static char g_dir[512];

#define CHECK(cond)                                                       \
  do {                                                                    \
    g_checks++;                                                           \
    if (!(cond)) {                                                        \
      g_failures++;                                                       \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
    }                                                                     \
  } while (0)

#define CHECK_POS(expected, actual)                                        \
  do {                                                                     \
    PbrPosStatus e_ = (expected), a_ = (actual);                           \
    g_checks++;                                                            \
    if (e_ != a_) {                                                        \
      g_failures++;                                                        \
      printf("FAIL %s:%d: expected '%s' got '%s'\n", __FILE__, __LINE__,   \
             pbr_position_status_string(e_), pbr_position_status_string(a_)); \
    }                                                                      \
  } while (0)

static const char *path_in(const char *name)
{
  static char bufs[8][700];
  static int k = 0;
  char *b = bufs[k++ % 8];
  snprintf(b, 700, "%s/%s", g_dir, name);
  return b;
}

/* ---------- EPUB fixture ---------- */

static void make_epub(const char *file)
{
  static const char *names[] = {"mimetype", "META-INF/container.xml", "OEBPS/content.opf",
                                "OEBPS/ch1.xhtml", "OEBPS/ch2.xhtml", "OEBPS/ch3.xhtml"};
  static const char *data[] = {
      "application/epub+zip",
      "<?xml version=\"1.0\"?><container version=\"1.0\" "
      "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles>"
      "<rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/>"
      "</rootfiles></container>",
      "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
      "<metadata/><manifest>"
      "<item id=\"c1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
      "<item id=\"c2\" href=\"ch2.xhtml\" media-type=\"application/xhtml+xml\"/>"
      "<item id=\"c3\" href=\"ch3.xhtml\" media-type=\"application/xhtml+xml\"/>"
      "</manifest><spine><itemref idref=\"c1\"/><itemref idref=\"c2\"/><itemref idref=\"c3\"/>"
      "</spine></package>",
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>1</title></head><body>"
      "<h1>Uno</h1><p>Primer capitulo leido.</p></body></html>",
      /* CFI /6/4!/4/4/1:N points into "Segundo ...". */
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>2</title></head><body>"
      "<h1>Dos</h1><p id=\"p2\">Segundo capitulo hasta aqui FUTURO1 resto.</p>"
      "<p>FUTURO2 parrafo siguiente.</p></body></html>",
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><p>FUTURO3 tercer capitulo.</p></body></html>"};
  mz_zip_archive z;
  size_t i;
  memset(&z, 0, sizeof z);
  if (!mz_zip_writer_init_file(&z, file, 0)) {
    printf("cannot create %s\n", file);
    exit(2);
  }
  for (i = 0; i < sizeof names / sizeof names[0]; i++)
    mz_zip_writer_add_mem(&z, names[i], data[i], strlen(data[i]),
                          (mz_uint)(i == 0 ? MZ_NO_COMPRESSION : MZ_DEFAULT_COMPRESSION));
  mz_zip_writer_finalize_archive(&z);
  mz_zip_writer_end(&z);
}

/* "Segundo capitulo hasta aqui " is 28 characters. */
#define CFI_OK "pbr:/webkit?##epubcfi(/6/4!/4/4/1:28)"

/* ---------- explorer-3.db fixture ---------- */

static void exec_sql(sqlite3 *db, const char *sql)
{
  char *err = NULL;
  if (sqlite3_exec(db, sql, NULL, NULL, &err) != SQLITE_OK) {
    printf("SQL error: %s\n  in: %s\n", err ? err : "?", sql);
    exit(2);
  }
}

typedef struct {
  int with_ext_columns; /* files.ext + files.modification_time */
  int wal;              /* journal_mode=WAL and keep writes in the -wal file */
} DbOpts;

/* Returns an open handle when opts->wal (the caller keeps it open so the data
 * stays only in the -wal file), otherwise closes it and returns NULL. */
static sqlite3 *make_db(const char *file, const DbOpts *o, const char *rows_sql)
{
  sqlite3 *db = NULL;
  char *sql;
  unlink(file);
  sql = sqlite3_mprintf("%s-wal", file);
  unlink(sql);
  sqlite3_free(sql);
  if (sqlite3_open(file, &db) != SQLITE_OK) exit(2);
  if (o && o->wal) {
    exec_sql(db, "PRAGMA journal_mode=WAL");
    sqlite3_wal_autocheckpoint(db, 0);
  }
  exec_sql(db,
           "CREATE TABLE books_settings(bookid INTEGER, profileid INTEGER, position TEXT,"
           " position_ts INTEGER, cpage INTEGER, npage INTEGER, completed INTEGER,"
           " opentime INTEGER, favorite INTEGER);"
           "CREATE TABLE books_impl(id INTEGER PRIMARY KEY, title TEXT, author TEXT);"
           "CREATE TABLE folders(id INTEGER PRIMARY KEY, name TEXT);");
  if (o && o->with_ext_columns)
    exec_sql(db, "CREATE TABLE files(id INTEGER PRIMARY KEY, book_id INTEGER, folder_id INTEGER,"
                 " filename TEXT, storageid INTEGER, fast_hash TEXT, ext TEXT,"
                 " modification_time INTEGER);");
  else
    exec_sql(db, "CREATE TABLE files(id INTEGER PRIMARY KEY, book_id INTEGER, folder_id INTEGER,"
                 " filename TEXT, storageid INTEGER, fast_hash TEXT);");
  sql = sqlite3_mprintf("INSERT INTO folders VALUES(1, %Q);", g_dir);
  exec_sql(db, sql);
  sqlite3_free(sql);
  exec_sql(db, rows_sql);
  if (o && o->wal) return db;
  sqlite3_close(db);
  return NULL;
}

/* Book 1 = book.epub (current), book 2 = older book. */
static char *rows(const char *position, long opentime1)
{
  return sqlite3_mprintf(
      "INSERT INTO books_impl VALUES(1,'Libro de prueba','Autora');"
      "INSERT INTO books_impl VALUES(2,'Otro libro','Otro');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(10,1,1,'book.epub');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(20,2,1,'other.epub');"
      "INSERT INTO books_settings VALUES(1,1,%Q,%ld,5,40,0,%ld,0);"
      "INSERT INTO books_settings VALUES(2,1,'pbr:/webkit?##epubcfi(/6/2!/4/4/1:3)',100,1,9,0,1000,0);",
      position, opentime1 + 10, opentime1);
}

static void write_db(const char *position, long opentime1)
{
  char *r = rows(position, opentime1);
  make_db(path_in("explorer-3.db"), NULL, r);
  sqlite3_free(r);
}

/* ---------- helpers to prove the firmware files are untouched ---------- */

typedef struct {
  long size;
  long mtime;
  unsigned long sum;
} FileId;

static FileId file_id(const char *p)
{
  FileId id = {-1, -1, 0};
  struct stat sb;
  FILE *f;
  int c;
  if (stat(p, &sb) != 0) return id;
  id.size = (long)sb.st_size;
  id.mtime = (long)sb.st_mtime;
  if ((f = fopen(p, "rb"))) {
    while ((c = fgetc(f)) != EOF) id.sum = id.sum * 131u + (unsigned long)c;
    fclose(f);
  }
  return id;
}

static int same_id(FileId a, FileId b)
{
  return a.size == b.size && a.mtime == b.mtime && a.sum == b.sum;
}

static int exists(const char *p)
{
  return access(p, F_OK) == 0;
}

static int contains(const char *hay, const char *needle)
{
  return strstr(hay, needle) != NULL;
}

static int ends_with(const char *s, const char *suffix)
{
  size_t a = strlen(s), b = strlen(suffix);
  return a >= b && strcmp(s + a - b, suffix) == 0;
}

/* ---------- tests ---------- */

static void test_ok_and_read_only(void)
{
  const char *db = path_in("explorer-3.db");
  PbrBookPosition b;
  PbrRecapSession s;
  PbrRecapReport r;
  FileId before, after;

  write_db(CFI_OK, 5000);
  before = file_id(db);
  sleep(1); /* any write would change the mtime */
  CHECK_POS(PBR_POS_OK, pbr_position_current(db, g_dir, &b));
  CHECK(b.book_id == 1);
  CHECK(strcmp(b.title, "Libro de prueba") == 0);
  CHECK(strcmp(b.position, CFI_OK) == 0);
  CHECK(strcmp(b.path, path_in("book.epub")) == 0);
  CHECK(b.cpage == 5 && b.npage == 40);

  pbr_recap_session_init(&s);
  CHECK(pbr_recap_session_refresh(&s, db, g_dir, &r) == 1);
  CHECK(r.ok == 1 && r.from_cache == 0);
  CHECK(strcmp(r.resolved.href, "OEBPS/ch2.xhtml") == 0);
  CHECK(r.resolved.spine_index == 1 && r.spine_count == 3);
  CHECK(r.resolved.precision == PBR_PRECISION_TEXT && r.resolved.text_offset == 28);
  CHECK(strcmp(r.resolved.element_id, "p2") == 0);
  CHECK(contains(r.tail, "Primer capitulo leido."));
  CHECK(ends_with(r.tail, "Segundo capitulo hasta aqui"));
  CHECK(!contains(r.tail, "FUTURO"));
  CHECK(r.text_bytes == strlen(r.tail)); /* small book: tail is the whole text */
  CHECK(r.documents_read == 2);

  after = file_id(db);
  CHECK(same_id(before, after));
  CHECK(!exists(path_in("explorer-3.db-wal")));
  CHECK(!exists(path_in("explorer-3.db-shm")));
  CHECK(!exists(path_in("explorer-3.db-journal")));
}

static void test_picks_most_recent_book(void)
{
  PbrBookPosition b;
  write_db(CFI_OK, 500); /* book 2 (opentime 1000) is now the most recent */
  CHECK_POS(PBR_POS_OK, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));
  CHECK(b.book_id == 2);
  CHECK(strcmp(b.path, path_in("other.epub")) == 0);
}

static void expect_error(const char *position, PbrPosStatus expected)
{
  PbrRecapSession s;
  PbrRecapReport r;
  PbrBookPosition b;
  write_db(position, 5000);
  CHECK_POS(expected, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));
  pbr_recap_session_init(&s);
  CHECK(pbr_recap_session_refresh(&s, path_in("explorer-3.db"), g_dir, &r) == 0);
  CHECK(r.ok == 0 && r.text_bytes == 0 && r.tail[0] == 0 && r.error[0] != 0);
  CHECK(strcmp(r.stage, "position") == 0);
  CHECK(r.pos_status == expected && pbr_recap_error_hint(&r)[0] != 0);
}

static void test_position_errors(void)
{
  char longpos[1500];
  expect_error("", PBR_POS_ERR_NO_POSITION);
  expect_error("pbr:/page?page=12", PBR_POS_ERR_NOT_EPUB_CFI);
  expect_error("epubcfi(/6/4!/4/4/1:28)", PBR_POS_ERR_NOT_EPUB_CFI); /* prefix is mandatory */
  expect_error("pdfloc:3", PBR_POS_ERR_NOT_EPUB_CFI);
  memset(longpos, 0, sizeof longpos);
  strcpy(longpos, "pbr:/webkit?##epubcfi(/6/4!/4/4");
  while (strlen(longpos) < 1200) strcat(longpos, "/2");
  strcat(longpos, "/1:0)");
  expect_error(longpos, PBR_POS_ERR_TOO_LONG);
}

static void test_epub_errors(void)
{
  PbrRecapSession s;
  PbrRecapReport r;
  const char *bad[] = {
      "pbr:/webkit?##epubcfi(/6/99!/4/4/1:2)",  /* spine item does not exist */
      "pbr:/webkit?##epubcfi(/6/4!/4/4/1:999)", /* offset past the text */
      "pbr:/webkit?##epubcfi(/6/4!/4/40/1:0)",  /* element does not exist */
      "pbr:/webkit?##epubcfi(/6/4!/4/4/1:2",    /* truncated */
  };
  size_t i;
  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    write_db(bad[i], 5000);
    pbr_recap_session_init(&s);
    CHECK(pbr_recap_session_refresh(&s, path_in("explorer-3.db"), g_dir, &r) == 0);
    CHECK(r.ok == 0 && r.text_bytes == 0 && r.tail[0] == 0);
    CHECK(strcmp(r.stage, "epub") == 0);
    CHECK(contains(r.error, "cannot be verified"));
    CHECK(r.epub_status != PBR_OK && contains(pbr_recap_error_hint(&r), "position"));
  }
}

static void test_file_errors(void)
{
  PbrBookPosition b;
  char *r;
  /* Current book's only file is not an EPUB. */
  r = sqlite3_mprintf("INSERT INTO books_impl VALUES(1,'P','A');"
                      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(10,1,1,'x.pdf');"
                      "INSERT INTO books_settings VALUES(1,1,%Q,10,1,2,0,9000,0);",
                      CFI_OK);
  make_db(path_in("explorer-3.db"), NULL, r);
  sqlite3_free(r);
  CHECK_POS(PBR_POS_ERR_NOT_EPUB, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));

  /* EPUB entry exists in the DB but not on disk. */
  r = sqlite3_mprintf("INSERT INTO books_impl VALUES(1,'P','A');"
                      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(10,1,1,'missing.epub');"
                      "INSERT INTO books_settings VALUES(1,1,%Q,10,1,2,0,9000,0);",
                      CFI_OK);
  make_db(path_in("explorer-3.db"), NULL, r);
  sqlite3_free(r);
  CHECK_POS(PBR_POS_ERR_NO_FILE, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));
  CHECK(b.epub_candidates == 1 && b.epub_readable == 0);

  /* Several entries: a missing copy is skipped, the readable one is used. */
  r = sqlite3_mprintf("INSERT INTO books_impl VALUES(1,'P','A');"
                      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(10,1,1,'book.epub');"
                      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(11,1,1,'gone.epub');"
                      "INSERT INTO books_settings VALUES(1,1,%Q,10,1,2,0,9000,0);",
                      CFI_OK);
  make_db(path_in("explorer-3.db"), NULL, r);
  sqlite3_free(r);
  CHECK_POS(PBR_POS_OK, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));
  CHECK(b.epub_candidates == 2 && b.epub_readable == 1);
  CHECK(strcmp(b.path, path_in("book.epub")) == 0);

  /* No book ever opened. */
  make_db(path_in("explorer-3.db"), NULL, "SELECT 1;");
  CHECK_POS(PBR_POS_ERR_NO_BOOK, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));

  /* Missing database / unexpected schema. */
  CHECK_POS(PBR_POS_ERR_COPY, pbr_position_current(path_in("nope.db"), g_dir, &b));
  {
    sqlite3 *db = NULL;
    unlink(path_in("explorer-3.db"));
    sqlite3_open(path_in("explorer-3.db"), &db);
    exec_sql(db, "CREATE TABLE something(x);");
    sqlite3_close(db);
  }
  CHECK_POS(PBR_POS_ERR_SCHEMA, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));

  /* Not a database at all. */
  {
    FILE *f = fopen(path_in("explorer-3.db"), "wb");
    fputs("this is not sqlite", f);
    fclose(f);
  }
  CHECK(pbr_position_current(path_in("explorer-3.db"), g_dir, &b) == PBR_POS_ERR_SNAPSHOT);
  CHECK_POS(PBR_POS_ERR_ARG, pbr_position_current(NULL, g_dir, &b));
  CHECK_POS(PBR_POS_ERR_TMP, pbr_position_current(path_in("explorer-3.db"), "/nonexistent/dir", &b));
}

static void test_optional_columns(void)
{
  DbOpts o = {1, 0};
  PbrBookPosition b;
  char *r = sqlite3_mprintf("INSERT INTO books_impl VALUES(1,'P','A');"
                            "INSERT INTO files VALUES(10,1,1,'book.epub',1,'h','epub',200);"
                            "INSERT INTO files VALUES(11,1,1,'gone.epub',1,'h','epub',300);"
                            "INSERT INTO books_settings VALUES(1,1,%Q,10,1,2,0,9000,0);",
                            CFI_OK);
  make_db(path_in("explorer-3.db"), &o, r);
  sqlite3_free(r);
  CHECK_POS(PBR_POS_OK, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));
  CHECK(strcmp(b.path, path_in("book.epub")) == 0);
}

static void test_no_title_table(void)
{
  PbrBookPosition b;
  sqlite3 *db = NULL;
  write_db(CFI_OK, 5000);
  sqlite3_open(path_in("explorer-3.db"), &db);
  exec_sql(db, "DROP TABLE books_impl;");
  sqlite3_close(db);
  CHECK_POS(PBR_POS_OK, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));
  CHECK(b.title[0] == 0 && b.book_id == 1);
}

/* The firmware may keep the latest position only in explorer-3.db-wal. The
 * copy must include it, and the original -wal must stay untouched. */
static void test_wal(void)
{
  DbOpts o = {0, 1};
  sqlite3 *writer;
  PbrBookPosition b;
  FileId main_before, wal_before;
  char *r = rows("pbr:/webkit?##epubcfi(/6/2!/4/4/1:3)", 5000);

  writer = make_db(path_in("explorer-3.db"), &o, r);
  sqlite3_free(r);
  exec_sql(writer, "UPDATE books_settings SET position='" CFI_OK "' WHERE bookid=1;");
  CHECK(exists(path_in("explorer-3.db-wal")));
  main_before = file_id(path_in("explorer-3.db"));
  wal_before = file_id(path_in("explorer-3.db-wal"));
  sleep(1);
  CHECK_POS(PBR_POS_OK, pbr_position_current(path_in("explorer-3.db"), g_dir, &b));
  CHECK(strcmp(b.position, CFI_OK) == 0); /* value only present in the WAL */
  CHECK(same_id(main_before, file_id(path_in("explorer-3.db"))));
  CHECK(same_id(wal_before, file_id(path_in("explorer-3.db-wal"))));
  sqlite3_close(writer);
}

static void test_cache(void)
{
  const char *db = path_in("explorer-3.db");
  const char *cache = path_in("extract.cache");
  PbrRecapSession s, s2;
  PbrRecapReport r;
  size_t first_bytes;
  struct utimbuf ut;

  write_db(CFI_OK, 5000);
  pbr_recap_session_init(&s);
  CHECK(pbr_recap_session_refresh(&s, db, g_dir, &r) == 1 && !r.from_cache);
  first_bytes = r.text_bytes;

  /* Same position: not processed again. */
  CHECK(pbr_recap_session_refresh(&s, db, g_dir, &r) == 1);
  CHECK(r.from_cache == 1 && r.epub_ms == 0 && r.text_bytes == first_bytes);
  CHECK(ends_with(r.tail, "Segundo capitulo hasta aqui"));

  /* Persistent cache: a new launch reuses it. */
  unlink(cache);
  CHECK(pbr_recap_session_save(&s, cache) == 1);
  CHECK(!exists(path_in("extract.cache.tmp")));
  CHECK(pbr_recap_session_load(&s2, cache) == 1);
  CHECK(pbr_recap_session_refresh(&s2, db, g_dir, &r) == 1 && r.from_cache == 1);

  /* Only cpage/opentime change (same CFI): still reused. */
  write_db(CFI_OK, 6000);
  CHECK(pbr_recap_session_refresh(&s2, db, g_dir, &r) == 1 && r.from_cache == 1);
  CHECK(r.book.opentime == 6000);

  /* Position moves forward: processed again, more text. */
  write_db("pbr:/webkit?##epubcfi(/6/4!/4/6/1:7)", 7000);
  CHECK(pbr_recap_session_refresh(&s2, db, g_dir, &r) == 1 && r.from_cache == 0);
  CHECK(r.text_bytes > first_bytes);
  CHECK(ends_with(r.tail, "FUTURO2"));
  CHECK(!contains(r.tail, "parrafo siguiente") && !contains(r.tail, "FUTURO3"));

  /* EPUB replaced (mtime changes): processed again. */
  ut.actime = ut.modtime = 1000000;
  utime(path_in("book.epub"), &ut);
  CHECK(pbr_recap_session_refresh(&s2, db, g_dir, &r) == 1 && r.from_cache == 0);

  /* Position becomes invalid: error, the cache never hides it. */
  write_db("", 8000);
  CHECK(pbr_recap_session_refresh(&s2, db, g_dir, &r) == 0 && r.ok == 0 && r.tail[0] == 0);
  write_db("pbr:/webkit?##epubcfi(/6/99!/4/4/1:2)", 8000);
  CHECK(pbr_recap_session_refresh(&s2, db, g_dir, &r) == 0 && r.ok == 0 && r.tail[0] == 0);

  /* Corrupt / foreign / truncated cache files are ignored. */
  {
    FILE *f = fopen(cache, "r+b");
    fseek(f, 0, SEEK_SET);
    fputc('X', f);
    fclose(f);
  }
  CHECK(pbr_recap_session_load(&s2, cache) == 0 && s2.valid == 0);
  CHECK(pbr_recap_session_save(&s, cache) == 1);
  CHECK(truncate(cache, 100) == 0);
  CHECK(pbr_recap_session_load(&s2, cache) == 0);
  CHECK(pbr_recap_session_load(&s2, path_in("no-such.cache")) == 0);

  /* A failed session is never saved. */
  pbr_recap_session_init(&s2);
  CHECK(pbr_recap_session_save(&s2, cache) == 0);
}

/* Phase 5: "Lecturas en curso" list. */
static void test_recent(void)
{
  const char *db = path_in("explorer-3.db");
  PbrBookPosition list[8];
  PbrRecapSession s;
  PbrRecapReport r;
  size_t n = 99;
  FileId before;
  char *rows_sql = sqlite3_mprintf(
      "INSERT INTO books_impl VALUES(1,'Libro de prueba','Autora');"
      "INSERT INTO books_impl VALUES(2,'Terminado','X');"
      "INSERT INTO books_impl VALUES(3,'Un PDF','X');"
      "INSERT INTO books_impl VALUES(4,'Otro libro','Otro');"
      "INSERT INTO books_impl VALUES(5,'Sin fichero','X');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(10,1,1,'book.epub');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(20,2,1,'other.epub');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(30,3,1,'x.pdf');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(40,4,1,'other.epub');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(50,5,1,'missing.epub');"
      "INSERT INTO books_settings VALUES(1,1,%Q,9010,5,40,0,9000,0);"
      "INSERT INTO books_settings VALUES(1,2,%Q,60,1,40,0,50,0);" /* older row, other profile */
      "INSERT INTO books_settings VALUES(2,1,%Q,8010,39,40,1,8000,0);" /* completed */
      "INSERT INTO books_settings VALUES(3,1,'pdfloc:3',7010,1,9,0,7000,0);"
      "INSERT INTO books_settings VALUES(4,1,'pbr:/webkit?##epubcfi(/6/2!/4/4/1:3)',6010,0,0,0,6000,0);"
      "INSERT INTO books_settings VALUES(4,2,%Q,100,1,9,0,100,0);" /* older row, same book */
      "INSERT INTO books_settings VALUES(5,1,%Q,5010,1,9,0,5000,0);"
      "INSERT INTO books_impl VALUES(6,'Sin empezar','X');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(60,6,1,'book.epub');"
      "INSERT INTO books_settings VALUES(6,1,%Q,8510,1,400,0,8500,0);" /* 1 page read: not listed */
      "INSERT INTO books_impl VALUES(7,'Recien abierto','X');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(70,7,1,'book.epub');"
      "INSERT INTO books_settings VALUES(7,1,%Q,8410,0,400,0,8400,0);" /* first page: not listed */
      "INSERT INTO books_impl VALUES(8,'Dos paginas','X');"
      "INSERT INTO files(id,book_id,folder_id,filename) VALUES(80,8,1,'book.epub');"
      "INSERT INTO books_settings VALUES(8,1,%Q,5510,2,400,0,5500,0);", /* 2 pages read (0 %): listed */
      CFI_OK, CFI_OK, CFI_OK, CFI_OK, CFI_OK, CFI_OK, CFI_OK, CFI_OK);
  make_db(db, NULL, rows_sql);
  sqlite3_free(rows_sql);
  before = file_id(db);

  CHECK_POS(PBR_POS_OK, pbr_position_recent(db, g_dir, list, 8, &n));
  CHECK(n == 3);
  CHECK(n >= 3 && list[2].book_id == 8 && pbr_position_percent(&list[2]) == 0);
  CHECK(n >= 1 && list[0].book_id == 1 && strcmp(list[0].author, "Autora") == 0);
  CHECK(n >= 1 && strcmp(list[0].path, path_in("book.epub")) == 0 && list[0].opentime == 9000);
  CHECK(n >= 1 && pbr_position_percent(&list[0]) == 15); /* (5+1)*100/40 */
  CHECK(n >= 2 && list[1].book_id == 4 && strcmp(list[1].title, "Otro libro") == 0);
  CHECK(n >= 2 && pbr_position_percent(&list[1]) == -1); /* npage 0: unknown */
  CHECK(same_id(before, file_id(db)));

  /* max limits the list; the newest stays first. */
  CHECK_POS(PBR_POS_OK, pbr_position_recent(db, g_dir, list, 1, &n));
  CHECK(n == 1 && list[0].book_id == 1);
  CHECK_POS(PBR_POS_ERR_ARG, pbr_position_recent(db, g_dir, list, 0, &n));
  CHECK_POS(PBR_POS_ERR_COPY, pbr_position_recent(path_in("nope.db"), g_dir, list, 8, &n));
  CHECK(n == 0);

  /* A book chosen from the list is verified like the current one. */
  CHECK_POS(PBR_POS_OK, pbr_position_recent(db, g_dir, list, 8, &n));
  pbr_recap_session_init(&s);
  CHECK(n >= 2 && pbr_recap_session_refresh_book(&s, &list[1], &r) == 1);
  CHECK(r.ok && r.book.book_id == 4 && !contains(r.tail, "FUTURO"));
  CHECK(n >= 1 && pbr_recap_session_refresh_book(&s, &list[0], &r) == 1);
  CHECK(ends_with(r.tail, "Segundo capitulo hasta aqui"));
  {
    PbrBookPosition bad = list[0];
    bad.position[0] = 0;
    CHECK(pbr_recap_session_refresh_book(&s, &bad, &r) == 0 && r.ok == 0);
  }

  /* No books in progress: OK with an empty list. */
  make_db(db, NULL, "SELECT 1;");
  CHECK_POS(PBR_POS_OK, pbr_position_recent(db, g_dir, list, 8, &n));
  CHECK(n == 0);
}

/* Phase 5: one saved recap per book, valid only for the same position/file. */
static void test_store(void)
{
  char dir[700]; /* own copy: path_in() reuses its buffers */
  PbrBookPosition b;
  PbrRecapStoreInfo info;
  struct stat sb;
  struct utimbuf ut;
  char buf[256];

  snprintf(dir, sizeof dir, "%s", path_in("recaps"));
  memset(&b, 0, sizeof b);
  b.book_id = 7;
  snprintf(b.position, sizeof b.position, "%s", CFI_OK);
  snprintf(b.path, sizeof b.path, "%s", path_in("book.epub"));
  CHECK(stat(b.path, &sb) == 0);

  CHECK(pbr_recap_store_load(dir, &b, buf, sizeof buf, NULL) == 0); /* nothing yet */
  CHECK(pbr_recap_store_save(dir, &b, (long long)sb.st_size, (long long)sb.st_mtime,
                             "RESUMEN\nTexto.\n") == 1);
  CHECK(!exists(path_in("recaps/7.txt.tmp")));
  memset(&info, 0, sizeof info);
  CHECK(pbr_recap_store_load(dir, &b, buf, sizeof buf, &info) == 1);
  CHECK(strcmp(buf, "RESUMEN\nTexto.\n") == 0 && info.created > 0);
  CHECK(pbr_recap_store_load(dir, &b, NULL, 0, NULL) == 1);
  CHECK(pbr_recap_store_load(dir, &b, buf, 6, NULL) == 1 && strcmp(buf, "RESUM") == 0);

  /* Read further: the saved recap no longer applies. */
  {
    PbrBookPosition moved = b;
    snprintf(moved.position, sizeof moved.position, "pbr:/webkit?##epubcfi(/6/4!/4/6/1:7)");
    CHECK(pbr_recap_store_load(dir, &moved, buf, sizeof buf, NULL) == 0);
    moved = b;
    moved.book_id = 8;
    CHECK(pbr_recap_store_load(dir, &moved, buf, sizeof buf, NULL) == 0);
  }
  /* EPUB file changed: ignored too. */
  ut.actime = ut.modtime = 2000000;
  utime(b.path, &ut);
  CHECK(pbr_recap_store_load(dir, &b, buf, sizeof buf, NULL) == 0);
  /* Positions with a newline are refused (would break the format). */
  snprintf(b.position, sizeof b.position, "a\nb");
  CHECK(pbr_recap_store_save(dir, &b, 1, 1, "x") == 0);

  /* "Delete saved recaps": only the store's own files go. */
  snprintf(b.position, sizeof b.position, "%s", CFI_OK);
  b.book_id = 8;
  CHECK(pbr_recap_store_save(dir, &b, 1, 1, "x") == 1);
  {
    FILE *f = fopen(path_in("recaps/notes.md"), "w");
    if (f) fclose(f);
    f = fopen(path_in("recaps/9.txt.tmp"), "w");
    if (f) fclose(f);
  }
  CHECK(pbr_recap_store_clear(dir) == 2); /* 7.txt and 8.txt */
  CHECK(!exists(path_in("recaps/7.txt")) && !exists(path_in("recaps/8.txt")));
  CHECK(!exists(path_in("recaps/9.txt.tmp")) && exists(path_in("recaps/notes.md")));
  CHECK(pbr_recap_store_clear(dir) == 0);
  CHECK(pbr_recap_store_clear(path_in("no_such_dir")) == 0);
  unlink(path_in("recaps/notes.md"));
  rmdir(dir);
}

/* For every offset of the target text node, the extracted text ends exactly at
 * the offset: nothing after the CFI ever appears. */
static void test_anti_spoiler_sweep(void)
{
  static const char *node = "Segundo capitulo hasta aqui FUTURO1 resto.";
  size_t off, n = strlen(node);
  PbrRecapSession s;
  PbrRecapReport r;
  char cfi[128], expected[128];
  int bad = 0;

  for (off = 0; off <= n; off++) {
    snprintf(cfi, sizeof cfi, "pbr:/webkit?##epubcfi(/6/4!/4/4/1:%lu)", (unsigned long)off);
    write_db(cfi, 5000);
    pbr_recap_session_init(&s);
    if (pbr_recap_session_refresh(&s, path_in("explorer-3.db"), g_dir, &r) != 1) {
      bad++;
      continue;
    }
    if (contains(r.tail, "FUTURO") && off < 34) bad++;
    if (contains(r.tail, "FUTURO2") || contains(r.tail, "FUTURO3")) bad++;
    /* Allowing for trim_partial_word, the tail is a prefix of the node text. */
    snprintf(expected, sizeof expected, "%.*s", (int)off, node);
    {
      /* Text ends "...Dos" (cut before the first word) or "...Dos\n<prefix>". */
      const char *p = strstr(r.tail, "Dos");
      if (!p) {
        bad++;
      } else {
        p += 3;
        if (*p == '\n') p++;
        if (strncmp(p, expected, strlen(p)) != 0) bad++;
      }
    }
  }
  CHECK(bad == 0);
}

int main(int argc, char **argv)
{
  const char *base = argc > 1 ? argv[1] : ".";
  snprintf(g_dir, sizeof g_dir, "%s/recap_fixture_XXXXXX", base);
  if (!mkdtemp(g_dir)) {
    printf("cannot create fixture dir\n");
    return 2;
  }
  {
    /* mkdtemp may return a relative path; the firmware stores absolute ones. */
    char abs[4096]; /* realpath() needs PATH_MAX bytes */
    if (realpath(g_dir, abs) && strlen(abs) < sizeof g_dir) memcpy(g_dir, abs, strlen(abs) + 1);
  }
  make_epub(path_in("book.epub"));
  make_epub(path_in("other.epub"));

  test_ok_and_read_only();
  test_picks_most_recent_book();
  test_position_errors();
  test_epub_errors();
  test_file_errors();
  test_optional_columns();
  test_no_title_table();
  test_wal();
  test_cache();
  test_anti_spoiler_sweep();
  test_recent();
  test_store();

  {
    /* Leave nothing behind (only files created by this program). */
    static const char *leftovers[] = {"book.epub", "other.epub", "explorer-3.db", "explorer-3.db-wal",
                                      "explorer-3.db-shm", "explorer-3.db-journal", "extract.cache",
                                      "extract.cache.tmp"};
    size_t i;
    for (i = 0; i < sizeof leftovers / sizeof leftovers[0]; i++) unlink(path_in(leftovers[i]));
    if (rmdir(g_dir) != 0) printf("note: fixture dir not empty: %s\n", g_dir);
  }
  printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
