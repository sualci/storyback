/* Host tests for src/common/pbr_sha256 and src/app/pbr_update (version
 * compare, GitHub release parsing, checked install). No network: the HTTP
 * transport and the downloader are fakes; files live in a fresh temporary
 * folder under the build directory. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../third_party/miniz/miniz.h"
#include "app/pbr_update.h"
#include "common/pbr_sha256.h"
#include "common/pbr_version.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                       \
  do {                                                                    \
    g_checks++;                                                           \
    if (!(cond)) {                                                        \
      g_failures++;                                                       \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
    }                                                                     \
  } while (0)

static char g_dir[600];

static const char *path_in(const char *name)
{
  static char bufs[8][700];
  static int k = 0;
  char *b = bufs[k++ % 8];
  snprintf(b, 700, "%s/%s", g_dir, name);
  return b;
}

static void write_bytes(const char *path, const void *p, size_t n)
{
  FILE *f = fopen(path, "wb");
  if (!f) return; /* the missing-folder case */
  fwrite(p, 1, n, f);
  fclose(f);
}

static size_t read_bytes(const char *path, unsigned char *buf, size_t n)
{
  FILE *f = fopen(path, "rb");
  size_t got;
  if (!f) return 0;
  got = fread(buf, 1, n, f);
  fclose(f);
  return got;
}

static int exists(const char *path)
{
  struct stat sb;
  return stat(path, &sb) == 0;
}

/* ---------- SHA-256 ---------- */

static void hex_of(const void *p, size_t n, char out[65])
{
  PbrSha256 c;
  unsigned char d[32];
  pbr_sha256_init(&c);
  pbr_sha256_update(&c, p, n);
  pbr_sha256_final(&c, d);
  pbr_sha256_hex(d, out);
}

static void test_sha256(void)
{
  char hex[65];
  unsigned char d[32];
  unsigned long size = 0;
  PbrSha256 c;
  char *million;
  size_t i;

  hex_of("", 0, hex);
  CHECK(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);
  hex_of("abc", 3, hex);
  CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
  hex_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, hex);
  CHECK(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0);

  /* One million 'a', fed in uneven pieces. */
  million = (char *)malloc(1000000);
  memset(million, 'a', 1000000);
  pbr_sha256_init(&c);
  for (i = 0; i < 1000000;) {
    size_t n = (i % 7 + 1) * 61;
    if (n > 1000000 - i) n = 1000000 - i;
    pbr_sha256_update(&c, million + i, n);
    i += n;
  }
  pbr_sha256_final(&c, d);
  pbr_sha256_hex(d, hex);
  CHECK(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0);

  write_bytes(path_in("million"), million, 1000000);
  CHECK(pbr_sha256_file(path_in("million"), d, &size));
  CHECK(size == 1000000);
  pbr_sha256_hex(d, hex);
  CHECK(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0);
  CHECK(!pbr_sha256_file(path_in("missing"), d, NULL));
  free(million);
}

/* ---------- versions ---------- */

static int cmp_of(const char *a, const char *b)
{
  int c = 99;
  if (!pbr_version_compare(a, b, &c)) return 99;
  return c;
}

static void test_versions(void)
{
  long v[3];
  int pre = -1;

  CHECK(pbr_version_parse("1.2.3", v, &pre) && v[0] == 1 && v[1] == 2 && v[2] == 3 && pre == 0);
  CHECK(pbr_version_parse("v10.0.12", v, &pre) && v[0] == 10 && v[2] == 12);
  CHECK(pbr_version_parse("1.2.3-beta.1", v, &pre) && pre == 1);
  CHECK(pbr_version_parse("1.2.3+build5", v, &pre) && pre == 0);
  CHECK(!pbr_version_parse("1.2", v, NULL));
  CHECK(!pbr_version_parse("1.2.3.4", v, NULL));
  CHECK(!pbr_version_parse("1.2.x", v, NULL));
  CHECK(!pbr_version_parse("", v, NULL));
  CHECK(!pbr_version_parse("release", v, NULL));
  CHECK(!pbr_version_parse("1.2.3-", v, NULL));
  CHECK(!pbr_version_parse(" 1.2.3", v, NULL));
  CHECK(!pbr_version_parse(NULL, v, NULL));

  CHECK(cmp_of("1.0.0", "1.0.0") == 0);
  CHECK(cmp_of("1.0.0", "v1.0.0") == 0);
  CHECK(cmp_of("1.0.0", "1.0.1") < 0);
  CHECK(cmp_of("1.0.9", "1.1.0") < 0);
  CHECK(cmp_of("1.9.0", "1.10.0") < 0); /* numbers, not text */
  CHECK(cmp_of("2.0.0", "1.99.99") > 0);
  CHECK(cmp_of("1.1.0-beta", "1.1.0") < 0);
  CHECK(cmp_of("1.1.0", "1.1.0-rc.1") > 0);
  CHECK(cmp_of("1.1.0-rc.1", "1.0.0") > 0);
  CHECK(cmp_of("1.0.0", "garbage") == 99);
}

/* ---------- release JSON and check ---------- */

#define ABC_DIGEST "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

/* As GitHub returns it: other assets first, the ZIP with its digest. */
#define RELEASE_JSON(tag)                                                                              \
  "{\"tag_name\":\"" tag "\",\"name\":\"StoryBack " tag "\",\"draft\":false,\"prerelease\":false,"     \
  "\"html_url\":\"https://github.com/sualci/storyback/releases/tag/" tag "\",\"assets\":["               \
  "{\"name\":\"notes.txt\",\"size\":81,\"digest\":\"" ABC_DIGEST "\","                                  \
  "\"browser_download_url\":\"https://github.com/sualci/storyback/releases/download/" tag              \
  "/notes.txt\"},"                                                                                     \
  "{\"name\":\"StoryBack-" tag ".zip\",\"size\":131072,\"digest\":\"" ABC_DIGEST "\","                  \
  "\"browser_download_url\":\"https://github.com/sualci/storyback/releases/download/" tag              \
  "/StoryBack-" tag ".zip\"}],\"body\":\"### Added\\n- things\"}"

static void test_digest(void)
{
  unsigned char d[32];
  char hex[65];
  CHECK(pbr_update_parse_digest(ABC_DIGEST, d));
  pbr_sha256_hex(d, hex);
  CHECK(strcmp(hex, ABC_DIGEST + 7) == 0);
  CHECK(pbr_update_parse_digest("sha256:BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", d));
  CHECK(!pbr_update_parse_digest("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", d));
  CHECK(!pbr_update_parse_digest("sha1:a9993e364706816aba3e25717850c26c9cd0d89d", d));
  CHECK(!pbr_update_parse_digest("sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015a", d));
  CHECK(!pbr_update_parse_digest("sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad0", d));
  CHECK(!pbr_update_parse_digest("sha256:zz7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", d));
  CHECK(!pbr_update_parse_digest("", d));
  CHECK(!pbr_update_parse_digest(NULL, d));
}

static void test_parse_release(void)
{
  static const char ok[] = RELEASE_JSON("v1.2.0");
  static const char no_assets[] = "{\"tag_name\":\"v1.2.0\",\"assets\":[]}";
  static const char no_digest[] =
      "{\"tag_name\":\"1.3.0\",\"assets\":[{\"name\":\"storyback.ZIP\",\"size\":10,"
      "\"browser_download_url\":\"https://example.com/storyback.ZIP\"}]}";
  static const char bad_digest[] =
      "{\"tag_name\":\"1.3.0\",\"assets\":[{\"name\":\"StoryBack.zip\",\"size\":10,\"digest\":null,"
      "\"browser_download_url\":\"https://example.com/StoryBack.zip\"}]}";
  static const char http_url[] =
      "{\"tag_name\":\"v1.2.0\",\"assets\":[{\"name\":\"StoryBack.zip\",\"size\":10,\"digest\":\"" ABC_DIGEST "\","
      "\"browser_download_url\":\"http://example.com/StoryBack.zip\"}]}";
  static const char other_zip[] =
      "{\"tag_name\":\"v1.2.0\",\"assets\":[{\"name\":\"Other.zip\",\"size\":10,\"digest\":\"" ABC_DIGEST "\","
      "\"browser_download_url\":\"https://example.com/Other.zip\"},{\"name\":\"StoryBack.app\",\"size\":10,"
      "\"digest\":\"" ABC_DIGEST "\",\"browser_download_url\":\"https://example.com/StoryBack.app\"}]}";
  PbrUpdateRelease rel;
  PbrUpdateResult r;
  char hex[65];

  memset(&r, 0, sizeof r);
  CHECK(pbr_update_parse_release(ok, strlen(ok), &rel, &r));
  CHECK(r.status == PBR_UPDATE_OK);
  CHECK(strcmp(rel.version, "1.2.0") == 0);
  CHECK(rel.zip_size == 131072);
  CHECK(strcmp(rel.zip_url,
               "https://github.com/sualci/storyback/releases/download/v1.2.0/StoryBack-v1.2.0.zip") == 0);
  CHECK(rel.has_digest);
  pbr_sha256_hex(rel.digest, hex);
  CHECK(strcmp(hex, ABC_DIGEST + 7) == 0);
  CHECK(pbr_update_installable(&rel));

  CHECK(pbr_update_parse_release(no_assets, strlen(no_assets), &rel, &r));
  CHECK(!rel.zip_url[0] && !pbr_update_installable(&rel));
  /* Any case for the name; no digest: seen, but not installable. */
  CHECK(pbr_update_parse_release(no_digest, strlen(no_digest), &rel, &r));
  CHECK(strcmp(rel.version, "1.3.0") == 0);
  CHECK(rel.zip_url[0] && !rel.has_digest && !pbr_update_installable(&rel));
  CHECK(pbr_update_parse_release(bad_digest, strlen(bad_digest), &rel, &r));
  CHECK(rel.zip_url[0] && !rel.has_digest && !pbr_update_installable(&rel));
  /* A plain-http download URL is never used. */
  CHECK(pbr_update_parse_release(http_url, strlen(http_url), &rel, &r));
  CHECK(!rel.zip_url[0] && !pbr_update_installable(&rel));
  /* Only StoryBack*.zip counts. */
  CHECK(pbr_update_parse_release(other_zip, strlen(other_zip), &rel, &r));
  CHECK(!rel.zip_url[0] && !pbr_update_installable(&rel));

  CHECK(!pbr_update_parse_release("{\"name\":\"x\"}", 12, &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_BAD_RESPONSE);
  CHECK(!pbr_update_parse_release("{\"tag_name\":\"latest\"}", 21, &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_BAD_RESPONSE);
  CHECK(!pbr_update_parse_release("not json", 8, &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_BAD_RESPONSE);
}

typedef struct {
  PbrHttpError error;
  long status;
  const char *body;
  char url[512];
  int calls;
  int had_accept;
} FakeHttp;

static int fake_http(void *ctx, const char *url, const char *const *headers, const char *body, size_t body_len,
                     long timeout_s, PbrHttpResponse *out)
{
  FakeHttp *f = (FakeHttp *)ctx;
  size_t i;
  (void)body_len;
  (void)timeout_s;
  memset(out, 0, sizeof *out);
  f->calls++;
  snprintf(f->url, sizeof f->url, "%s", url);
  for (i = 0; headers && headers[i]; i++)
    if (strcmp(headers[i], "Accept: application/vnd.github+json") == 0) f->had_accept = 1;
  if (body) return 0; /* a check never POSTs */
  out->error = f->error;
  if (f->error != PBR_HTTP_OK) {
    snprintf(out->detail, sizeof out->detail, "fake transport error");
    return 0;
  }
  out->status = f->status;
  out->body = (char *)malloc(strlen(f->body) + 1);
  strcpy(out->body, f->body);
  out->body_len = strlen(f->body);
  return 1;
}

static void test_check(void)
{
  FakeHttp f;
  PbrUpdateRelease rel;
  PbrUpdateResult r;

  memset(&f, 0, sizeof f);
  f.status = 200;
  f.body = RELEASE_JSON("v1.4.2");
  CHECK(pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(f.calls == 1 && f.had_accept);
  CHECK(strcmp(f.url, "https://api.github.com/repos/" STORYBACK_REPO "/releases/latest") == 0);
  CHECK(strcmp(rel.version, "1.4.2") == 0 && r.http_status == 200 && rel.newer);
  /* Same or older than the running version: not newer. */
  CHECK(pbr_update_check(fake_http, &f, "1.4.2", &rel, &r) && !rel.newer);
  CHECK(pbr_update_check(fake_http, &f, "1.10.0", &rel, &r) && !rel.newer);
  CHECK(pbr_update_check(fake_http, &f, "1.4.2-beta", &rel, &r) && rel.newer);
  /* An unusable running version cannot be compared. */
  CHECK(!pbr_update_check(fake_http, &f, "dev", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_BAD_RESPONSE && !rel.newer);

  f.status = 404;
  f.body = "{\"message\":\"Not Found\"}";
  CHECK(!pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_NO_RELEASE && r.http_status == 404);
  f.status = 403;
  CHECK(!pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_RATE_LIMIT);
  f.status = 502;
  CHECK(!pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_SERVER);
  f.status = 301; /* repository renamed or transferred */
  CHECK(!pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_MOVED);
  f.status = 200;
  f.body = "<html>";
  CHECK(!pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_BAD_RESPONSE);
  f.error = PBR_HTTP_ERR_TLS;
  CHECK(!pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_TLS && r.http_status == 0);
  f.error = PBR_HTTP_ERR_NETWORK;
  CHECK(!pbr_update_check(fake_http, &f, "1.0.0", &rel, &r));
  CHECK(r.status == PBR_UPDATE_ERR_NETWORK);
}

/* ---------- install ---------- */

/* A release ZIP in memory with a README and, if `entry` is given, the app
 * under that name. Free with mz_free(). */
static unsigned char *make_zip(const char *entry, const void *app, size_t len, size_t *out_len)
{
  mz_zip_archive z;
  void *buf = NULL;
  size_t n = 0;
  memset(&z, 0, sizeof z);
  if (!mz_zip_writer_init_heap(&z, 0, 0)) return NULL;
  if (!mz_zip_writer_add_mem(&z, "README.txt", "StoryBack", 9, MZ_DEFAULT_COMPRESSION) ||
      (entry && !mz_zip_writer_add_mem(&z, entry, app, len, MZ_DEFAULT_COMPRESSION)) ||
      !mz_zip_writer_finalize_heap_archive(&z, &buf, &n)) {
    mz_zip_writer_end(&z);
    return NULL;
  }
  mz_zip_writer_end(&z);
  *out_len = n;
  return (unsigned char *)buf;
}

/* A 32-bit little-endian ARM ELF header (softfp unless hard) plus a body. */
static size_t make_elf(unsigned char *buf, size_t n, int machine, int cls, int hard)
{
  size_t i;
  memset(buf, 0, n);
  memcpy(buf, "\177ELF", 4);
  buf[4] = (unsigned char)cls;
  buf[5] = 1;
  buf[6] = 1;
  buf[16] = 2; /* ET_EXEC */
  buf[18] = (unsigned char)machine;
  buf[36] = 0x00;
  buf[37] = hard ? 0x04 : 0x02;
  buf[39] = 0x05; /* EABI5 */
  for (i = 52; i < n; i++) buf[i] = (unsigned char)(i * 7);
  return n;
}

typedef struct {
  const unsigned char *data; /* what the server sends for the ZIP URL */
  size_t len;
  long status;
  int fail;  /* transport error halfway through */
  int calls;
} FakeDl;

static int fake_download(void *ctx, const char *url, const char *const *headers, const char *path,
                         size_t max_bytes, long timeout_s, PbrHttpResponse *out)
{
  FakeDl *f = (FakeDl *)ctx;
  (void)url;
  (void)headers;
  (void)timeout_s;
  memset(out, 0, sizeof *out);
  f->calls++;
  if (f->fail) {
    write_bytes(path, f->data, f->len / 2); /* half a file left behind */
    out->error = PBR_HTTP_ERR_NETWORK;
    snprintf(out->detail, sizeof out->detail, "connection reset");
    return 0;
  }
  if (f->len > max_bytes) {
    out->error = PBR_HTTP_ERR_TOO_LARGE;
    return 0;
  }
  write_bytes(path, f->data, f->len);
  out->status = f->status;
  out->error = PBR_HTTP_OK;
  return 1;
}

static const char OLD_APP[] = "old app";

static int app_unchanged(void)
{
  unsigned char buf[64];
  size_t n = read_bytes(path_in("apps/StoryBack.app"), buf, sizeof buf);
  return n == sizeof OLD_APP - 1 && memcmp(buf, OLD_APP, n) == 0;
}

static int no_temp_files(void)
{
  return !exists(path_in("work/update.zip.tmp")) && !exists(path_in("apps/StoryBack.app.tmp"));
}

static void reset_app(void)
{
  write_bytes(path_in("apps/StoryBack.app"), OLD_APP, sizeof OLD_APP - 1);
}

/* A release whose ZIP asset is `data` (size and digest as GitHub reports). */
static void setup_release(PbrUpdateRelease *rel, FakeDl *f, const unsigned char *data, size_t len)
{
  PbrSha256 c;
  memset(rel, 0, sizeof *rel);
  snprintf(rel->version, sizeof rel->version, "9.9.9");
  snprintf(rel->zip_url, sizeof rel->zip_url, "https://example.com/v9.9.9/StoryBack-v9.9.9.zip");
  rel->zip_size = (unsigned long)len;
  pbr_sha256_init(&c);
  pbr_sha256_update(&c, data, len);
  pbr_sha256_final(&c, rel->digest);
  rel->has_digest = 1;
  memset(f, 0, sizeof *f);
  f->data = data;
  f->len = len;
  f->status = 200;
}

static void test_install(void)
{
  static unsigned char app[4096], other[4096];
  unsigned char got[4096], *zip, *zip2;
  size_t zip_len = 0, zip2_len = 0;
  PbrUpdateRelease rel;
  PbrUpdateResult r;
  FakeDl f;
  char app_path[700], work[700]; /* path_in() reuses its buffers */

  snprintf(app_path, sizeof app_path, "%s", path_in("apps/StoryBack.app"));
  snprintf(work, sizeof work, "%s", path_in("work"));
  mkdir(path_in("apps"), 0755);
  mkdir(path_in("work"), 0755);
  make_elf(app, sizeof app, 40, 1, 0);

  /* ELF header checks. */
  write_bytes(path_in("elf"), app, sizeof app);
  CHECK(pbr_update_is_app(path_in("elf")));
  make_elf(other, sizeof other, 62 /* x86-64 */, 1, 0);
  write_bytes(path_in("elf"), other, sizeof other);
  CHECK(!pbr_update_is_app(path_in("elf")));
  make_elf(other, sizeof other, 40, 2 /* 64-bit */, 0);
  write_bytes(path_in("elf"), other, sizeof other);
  CHECK(!pbr_update_is_app(path_in("elf")));
  make_elf(other, sizeof other, 40, 1, 1 /* hard-float */);
  write_bytes(path_in("elf"), other, sizeof other);
  CHECK(!pbr_update_is_app(path_in("elf")));
  write_bytes(path_in("elf"), "\177ELF", 4);
  CHECK(!pbr_update_is_app(path_in("elf")));
  CHECK(!pbr_update_is_app(path_in("missing")));

  zip = make_zip(PBR_UPDATE_ZIP_ENTRY, app, sizeof app, &zip_len);
  CHECK(zip != NULL);

  /* Success: the app is extracted and replaced, nothing is left behind. */
  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  CHECK(pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_OK && f.calls == 1);
  CHECK(read_bytes(app_path, got, sizeof got) == sizeof app && memcmp(got, app, sizeof app) == 0);
  CHECK(no_temp_files());

  /* The app under applications/ (a ZIP to extract into the reader's top folder) works too. */
  reset_app();
  zip2 = make_zip("applications/StoryBack.app", app, sizeof app, &zip2_len);
  setup_release(&rel, &f, zip2, zip2_len);
  CHECK(pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(read_bytes(app_path, got, sizeof got) == sizeof app && memcmp(got, app, sizeof app) == 0);
  mz_free(zip2);

  /* Leftovers of an interrupted update are cleaned up. */
  reset_app();
  write_bytes(path_in("apps/StoryBack.app.tmp"), "junk", 4);
  write_bytes(path_in("work/update.zip.tmp"), "junk", 4);
  setup_release(&rel, &f, zip, zip_len);
  CHECK(pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(no_temp_files());

  /* Digest differs from GitHub's. */
  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  rel.digest[0] ^= 1;
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_CHECKSUM);
  CHECK(app_unchanged() && no_temp_files());

  /* Size differs from GitHub's. */
  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  rel.zip_size = (unsigned long)zip_len + 1;
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_CHECKSUM);
  CHECK(app_unchanged() && no_temp_files());

  /* The server sends more than GitHub's size: the download stops there. */
  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  rel.zip_size = (unsigned long)zip_len - 1;
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_TOO_LARGE);
  CHECK(app_unchanged() && no_temp_files());

  /* A ZIP without the app where it is expected (packaging problem). */
  reset_app();
  zip2 = make_zip("other/StoryBack.app", app, sizeof app, &zip2_len);
  setup_release(&rel, &f, zip2, zip2_len);
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_BAD_RELEASE);
  CHECK(app_unchanged() && no_temp_files());
  mz_free(zip2);

  /* Not a ZIP at all (but matching its digest). */
  reset_app();
  setup_release(&rel, &f, app, sizeof app);
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_BAD_RELEASE);
  CHECK(app_unchanged() && no_temp_files());

  /* A valid ZIP, but not an ARM executable inside. */
  reset_app();
  make_elf(other, sizeof other, 3 /* i386 */, 1, 0);
  zip2 = make_zip(PBR_UPDATE_ZIP_ENTRY, other, sizeof other, &zip2_len);
  setup_release(&rel, &f, zip2, zip2_len);
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_NOT_APP);
  CHECK(app_unchanged() && no_temp_files());
  mz_free(zip2);

  /* HTTP errors and a broken transfer. */
  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  f.status = 404;
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_NO_ASSET && r.http_status == 404);
  CHECK(app_unchanged() && no_temp_files());

  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  f.status = 503;
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_SERVER);
  CHECK(app_unchanged() && no_temp_files());

  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  f.fail = 1;
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_NETWORK);
  CHECK(app_unchanged() && no_temp_files());

  /* Not installable (no GitHub digest): nothing is downloaded. */
  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  rel.has_digest = 0;
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_NO_ASSET && f.calls == 0);
  CHECK(app_unchanged());

  /* Work folder missing: I/O error, app untouched. */
  reset_app();
  setup_release(&rel, &f, zip, zip_len);
  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, path_in("no-such-dir"), &r));
  CHECK(r.status == PBR_UPDATE_ERR_IO);
  CHECK(app_unchanged());
  mz_free(zip);
}

/* The app cannot be replaced (here: its path is a non-empty folder, so
 * rename() fails): an I/O error, and nothing is left next to it. */
static void test_replace_fails(void)
{
  static unsigned char app[2048];
  unsigned char *zip;
  size_t zip_len = 0;
  PbrUpdateRelease rel;
  PbrUpdateResult r;
  FakeDl f;
  char app_path[700], work[700];

  snprintf(app_path, sizeof app_path, "%s", path_in("busy/StoryBack.app"));
  snprintf(work, sizeof work, "%s", path_in("work"));
  mkdir(path_in("busy"), 0755);
  mkdir(app_path, 0755);
  write_bytes(path_in("busy/StoryBack.app/x"), "x", 1);
  make_elf(app, sizeof app, 40, 1, 0);
  zip = make_zip(PBR_UPDATE_ZIP_ENTRY, app, sizeof app, &zip_len);
  setup_release(&rel, &f, zip, zip_len);

  CHECK(!pbr_update_install(&rel, fake_download, &f, app_path, work, &r));
  CHECK(r.status == PBR_UPDATE_ERR_IO && strstr(r.detail, "rename") != NULL);
  CHECK(exists(path_in("busy/StoryBack.app/x")));
  CHECK(!exists(path_in("busy/StoryBack.app.tmp")) && !exists(path_in("work/update.zip.tmp")));
  mz_free(zip);
}
/* Removes the test folder and everything in it. */
static void remove_tree(const char *path)
{
  struct stat sb;
  DIR *d;
  struct dirent *e;
  char child[1200];
  if (lstat(path, &sb) != 0) return;
  if (S_ISDIR(sb.st_mode) && (d = opendir(path)) != NULL) {
    while ((e = readdir(d)) != NULL) {
      if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
      snprintf(child, sizeof child, "%s/%s", path, e->d_name);
      remove_tree(child);
    }
    closedir(d);
    rmdir(path);
    return;
  }
  remove(path);
}

int main(int argc, char **argv)
{
  const char *base = argc > 1 ? argv[1] : ".";
  snprintf(g_dir, sizeof g_dir, "%s/update_test_%ld", base, (long)getpid());
  if (mkdir(g_dir, 0755) != 0) {
    printf("cannot create %s\n", g_dir);
    return 1;
  }
  test_sha256();
  test_versions();
  test_parse_release();
  test_check();
  test_digest();
  test_install();
  test_replace_fails();
  remove_tree(g_dir);
  printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
