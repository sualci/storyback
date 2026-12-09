#include "app/pbr_update.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "../../third_party/miniz/miniz.h"
#include "common/pbr_json.h"

const char *pbr_update_status_string(PbrUpdateStatus s)
{
  switch (s) {
    case PBR_UPDATE_OK: return "ok";
    case PBR_UPDATE_ERR_NETWORK: return "network";
    case PBR_UPDATE_ERR_TLS: return "tls";
    case PBR_UPDATE_ERR_TIMEOUT: return "timeout";
    case PBR_UPDATE_ERR_NO_RELEASE: return "no_release";
    case PBR_UPDATE_ERR_RATE_LIMIT: return "rate_limit";
    case PBR_UPDATE_ERR_MOVED: return "moved";
    case PBR_UPDATE_ERR_SERVER: return "server";
    case PBR_UPDATE_ERR_BAD_RESPONSE: return "bad_response";
    case PBR_UPDATE_ERR_NO_ASSET: return "no_asset";
    case PBR_UPDATE_ERR_BAD_RELEASE: return "bad_release";
    case PBR_UPDATE_ERR_TOO_LARGE: return "too_large";
    case PBR_UPDATE_ERR_CHECKSUM: return "checksum";
    case PBR_UPDATE_ERR_NOT_APP: return "not_app";
    case PBR_UPDATE_ERR_IO: return "io";
  }
  return "unknown";
}

static int fail(PbrUpdateResult *r, PbrUpdateStatus st, const char *detail)
{
  r->status = st;
  snprintf(r->detail, sizeof r->detail, "%s", detail ? detail : "");
  return 0;
}

/* ---------- versions ---------- */

static int parse_number(const char **p, long *out)
{
  long v = 0;
  const char *s = *p;
  if (*s < '0' || *s > '9') return 0;
  while (*s >= '0' && *s <= '9') {
    if (v > 99999) return 0; /* no real version is that long */
    v = v * 10 + (*s++ - '0');
  }
  *p = s;
  *out = v;
  return 1;
}

int pbr_version_parse(const char *s, long v[3], int *prerelease)
{
  int i;
  if (!s) return 0;
  if (*s == 'v' || *s == 'V') s++;
  for (i = 0; i < 3; i++) {
    if (i > 0 && *s++ != '.') return 0;
    if (!parse_number(&s, &v[i])) return 0;
  }
  if (*s != 0 && *s != '-' && *s != '+') return 0;
  if (prerelease) *prerelease = *s == '-' && s[1] != 0;
  if (*s == '-' && s[1] == 0) return 0;
  return 1;
}

int pbr_version_compare(const char *a, const char *b, int *cmp)
{
  long va[3], vb[3];
  int pa, pb, i;
  if (!pbr_version_parse(a, va, &pa) || !pbr_version_parse(b, vb, &pb)) return 0;
  for (i = 0; i < 3; i++) {
    if (va[i] != vb[i]) {
      *cmp = va[i] < vb[i] ? -1 : 1;
      return 1;
    }
  }
  /* 1.2.0-beta < 1.2.0; two pre-releases of the same version count as equal. */
  *cmp = pa == pb ? 0 : (pa ? -1 : 1);
  return 1;
}

/* ---------- check ---------- */

static void copy_url(char *dst, size_t n, const char *src)
{
  /* Only https URLs, and only if they fit: a cut URL would point elsewhere. */
  dst[0] = 0;
  if (src && strncmp(src, "https://", 8) == 0 && strlen(src) < n) snprintf(dst, n, "%s", src);
}

/* "StoryBack*.zip", ignoring ASCII case. */
static int is_release_zip(const char *name)
{
  const size_t p = sizeof PBR_UPDATE_ZIP_PREFIX - 1;
  size_t len;
  if (!name || (len = strlen(name)) < p + 4) return 0;
  return strncasecmp(name, PBR_UPDATE_ZIP_PREFIX, p) == 0 && strcasecmp(name + len - 4, ".zip") == 0;
}

int pbr_update_parse_release(const char *json, size_t len, PbrUpdateRelease *rel, PbrUpdateResult *r)
{
  char err[128];
  PbrJson *root;
  const PbrJson *assets;
  const char *tag;
  long v[3];
  size_t i;

  memset(rel, 0, sizeof *rel);
  if (!(root = pbr_json_parse(json, len, err, sizeof err))) return fail(r, PBR_UPDATE_ERR_BAD_RESPONSE, err);
  tag = pbr_json_string(pbr_json_get(root, "tag_name"));
  if (tag && (tag[0] == 'v' || tag[0] == 'V')) tag++;
  if (!tag || strlen(tag) >= sizeof rel->version || !pbr_version_parse(tag, v, NULL)) {
    pbr_json_free(root);
    return fail(r, PBR_UPDATE_ERR_BAD_RESPONSE, tag ? "invalid tag_name" : "no tag_name");
  }
  snprintf(rel->version, sizeof rel->version, "%s", tag);
  assets = pbr_json_get(root, "assets");
  for (i = 0; assets && assets->type == PBR_JSON_ARRAY && i < assets->count; i++) {
    const PbrJson *a = pbr_json_at(assets, i);
    const char *digest = pbr_json_string(pbr_json_get(a, "digest"));
    const PbrJson *size = pbr_json_get(a, "size");
    /* The first StoryBack*.zip; any other asset is ignored. */
    if (!is_release_zip(pbr_json_string(pbr_json_get(a, "name")))) continue;
    copy_url(rel->zip_url, sizeof rel->zip_url, pbr_json_string(pbr_json_get(a, "browser_download_url")));
    rel->zip_size = size && size->type == PBR_JSON_NUMBER && size->number > 0 &&
                            size->number <= (double)PBR_UPDATE_MAX_ZIP_BYTES
                        ? (unsigned long)size->number
                        : 0;
    rel->has_digest = digest && pbr_update_parse_digest(digest, rel->digest);
    break;
  }
  pbr_json_free(root);
  r->status = PBR_UPDATE_OK;
  r->detail[0] = 0;
  return 1;
}

int pbr_update_installable(const PbrUpdateRelease *rel)
{
  return rel->zip_url[0] && rel->zip_size > 0 && rel->has_digest;
}

static PbrUpdateStatus map_transport(PbrHttpError e)
{
  switch (e) {
    case PBR_HTTP_ERR_NETWORK: return PBR_UPDATE_ERR_NETWORK;
    case PBR_HTTP_ERR_TLS: return PBR_UPDATE_ERR_TLS;
    case PBR_HTTP_ERR_TIMEOUT: return PBR_UPDATE_ERR_TIMEOUT;
    case PBR_HTTP_ERR_TOO_LARGE: return PBR_UPDATE_ERR_TOO_LARGE;
    default: return PBR_UPDATE_ERR_NETWORK;
  }
}

static PbrUpdateStatus map_status(long status)
{
  if (status == 404) return PBR_UPDATE_ERR_NO_RELEASE;
  if (status == 403 || status == 429) return PBR_UPDATE_ERR_RATE_LIMIT;
  if (status == 301 || status == 302 || status == 307 || status == 308) return PBR_UPDATE_ERR_MOVED;
  return PBR_UPDATE_ERR_SERVER;
}

static const char *const API_HEADERS[] = {"Accept: application/vnd.github+json",
                                          "X-GitHub-Api-Version: 2022-11-28", NULL};

int pbr_update_check(PbrHttpFn http, void *http_ctx, const char *running_version, PbrUpdateRelease *rel,
                     PbrUpdateResult *r)
{
  PbrHttpResponse resp;
  char detail[300];
  int ok, cmp = 0;

  memset(r, 0, sizeof *r);
  memset(rel, 0, sizeof *rel);
  if (!http(http_ctx, PBR_UPDATE_API_URL, API_HEADERS, NULL, 0, PBR_UPDATE_CHECK_TIMEOUT_S, &resp)) {
    ok = fail(r, map_transport(resp.error), resp.detail);
    pbr_http_response_free(&resp);
    return ok;
  }
  r->http_status = resp.status;
  if (resp.status != 200) {
    snprintf(detail, sizeof detail, "HTTP %ld from api.github.com", resp.status);
    pbr_http_response_free(&resp);
    return fail(r, map_status(r->http_status), detail);
  }
  ok = pbr_update_parse_release(resp.body ? resp.body : "", resp.body_len, rel, r);
  pbr_http_response_free(&resp);
  if (ok && !pbr_version_compare(rel->version, running_version, &cmp)) {
    snprintf(detail, sizeof detail, "cannot compare %.60s with %.60s", rel->version,
             running_version ? running_version : "(none)");
    return fail(r, PBR_UPDATE_ERR_BAD_RESPONSE, detail);
  }
  rel->newer = cmp > 0;
  return ok;
}

/* ---------- install ---------- */

static int hexval(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

int pbr_update_parse_digest(const char *digest, unsigned char out[PBR_SHA256_SIZE])
{
  unsigned char d[PBR_SHA256_SIZE];
  size_t k;
  if (!digest || strncmp(digest, "sha256:", 7) != 0 || strlen(digest + 7) != 2 * PBR_SHA256_SIZE) return 0;
  digest += 7;
  for (k = 0; k < PBR_SHA256_SIZE; k++) {
    int hi = hexval(digest[2 * k]), lo = hexval(digest[2 * k + 1]);
    if (hi < 0 || lo < 0) return 0;
    d[k] = (unsigned char)(hi << 4 | lo);
  }
  memcpy(out, d, sizeof d);
  return 1;
}

int pbr_update_is_app(const char *path)
{
  unsigned char h[52];
  unsigned long flags;
  unsigned type, machine;
  FILE *f = fopen(path, "rb");
  size_t n;
  if (!f) return 0;
  n = fread(h, 1, sizeof h, f);
  fclose(f);
  if (n != sizeof h || memcmp(h, "\177ELF", 4) != 0) return 0;
  if (h[4] != 1 /* ELFCLASS32 */ || h[5] != 1 /* little-endian */) return 0;
  type = h[16] | (unsigned)h[17] << 8;
  machine = h[18] | (unsigned)h[19] << 8;
  flags = h[36] | (unsigned long)h[37] << 8 | (unsigned long)h[38] << 16 | (unsigned long)h[39] << 24;
  if (type != 2 /* ET_EXEC */ && type != 3 /* ET_DYN */) return 0;
  if (machine != 40 /* EM_ARM */) return 0;
  return (flags & 0x400ul) == 0; /* EF_ARM_ABI_FLOAT_HARD: the firmware is softfp */
}

/* Downloads url into path, at most max bytes; 1 when a 200 answer was saved. */
static int download_to(PbrDownloadFn download, void *ctx, const char *url, const char *path, size_t max,
                       PbrUpdateResult *r)
{
  static const char *const headers[] = {"Accept: application/octet-stream", NULL};
  PbrHttpResponse resp;
  char detail[300];
  int ok = download(ctx, url, headers, path, max, PBR_UPDATE_TIMEOUT_S, &resp);
  if (!ok) {
    /* The downloader's own failures (creating or writing the file) are local. */
    fail(r, resp.error == PBR_HTTP_ERR_OTHER ? PBR_UPDATE_ERR_IO : map_transport(resp.error), resp.detail);
  } else {
    r->http_status = resp.status;
    if (resp.status != 200) {
      snprintf(detail, sizeof detail, "HTTP %ld downloading %s", resp.status,
               strrchr(url, '/') ? strrchr(url, '/') + 1 : url);
      ok = fail(r, resp.status == 404 ? PBR_UPDATE_ERR_NO_ASSET : map_status(resp.status), detail);
    }
  }
  pbr_http_response_free(&resp);
  if (!ok) remove(path);
  return ok;
}

/* Extracts the app from the checked ZIP into `out`. 1 on success; otherwise
 * fills r (a packaging problem of the release, not a damaged download: the
 * ZIP already matched GitHub's digest). */
static int extract_app(const char *zip_path, const char *out, PbrUpdateResult *r)
{
  static const char *const entries[] = {PBR_UPDATE_ZIP_ENTRY, "applications/" PBR_UPDATE_ZIP_ENTRY};
  mz_zip_archive zip;
  mz_zip_archive_file_stat st;
  int index = -1;
  size_t i;
  char detail[200];

  memset(&zip, 0, sizeof zip);
  if (!mz_zip_reader_init_file(&zip, zip_path, 0)) return fail(r, PBR_UPDATE_ERR_BAD_RELEASE, "not a ZIP file");
  for (i = 0; i < sizeof entries / sizeof entries[0] && index < 0; i++)
    index = mz_zip_reader_locate_file(&zip, entries[i], NULL, 0);
  if (index < 0 || !mz_zip_reader_file_stat(&zip, (mz_uint)index, &st) || st.m_is_directory) {
    mz_zip_reader_end(&zip);
    return fail(r, PBR_UPDATE_ERR_BAD_RELEASE, "ZIP without " PBR_UPDATE_ZIP_ENTRY);
  }
  if (st.m_is_encrypted || !st.m_is_supported || st.m_uncomp_size == 0 ||
      st.m_uncomp_size > PBR_UPDATE_MAX_APP_BYTES) {
    snprintf(detail, sizeof detail, "unusable entry %.100s (%lu bytes)", st.m_filename,
             (unsigned long)st.m_uncomp_size);
    mz_zip_reader_end(&zip);
    return fail(r, PBR_UPDATE_ERR_BAD_RELEASE, detail);
  }
  /* miniz checks the entry's CRC-32 while extracting. */
  if (!mz_zip_reader_extract_to_file(&zip, (mz_uint)index, out, 0)) {
    snprintf(detail, sizeof detail, "cannot extract %.100s: %.60s", st.m_filename,
             mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
    mz_zip_reader_end(&zip);
    remove(out);
    return fail(r, PBR_UPDATE_ERR_IO, detail);
  }
  mz_zip_reader_end(&zip);
  return 1;
}

int pbr_update_install(const PbrUpdateRelease *rel, PbrDownloadFn download, void *dl_ctx, const char *app_path,
                       const char *work_dir, PbrUpdateResult *r)
{
  char tmp_zip[600], tmp_app[600], detail[300];
  char want_hex[2 * PBR_SHA256_SIZE + 1], got_hex[2 * PBR_SHA256_SIZE + 1];
  unsigned char got[PBR_SHA256_SIZE];
  unsigned long size = 0;
  int extracted;

  memset(r, 0, sizeof *r);
  if (!pbr_update_installable(rel))
    return fail(r, PBR_UPDATE_ERR_NO_ASSET, "release without a StoryBack*.zip with a GitHub digest");
  if ((size_t)snprintf(tmp_zip, sizeof tmp_zip, "%s/update.zip.tmp", work_dir) >= sizeof tmp_zip ||
      (size_t)snprintf(tmp_app, sizeof tmp_app, "%s.tmp", app_path) >= sizeof tmp_app)
    return fail(r, PBR_UPDATE_ERR_IO, "path too long");
  remove(tmp_zip); /* leftovers of an interrupted update */
  remove(tmp_app);

  /* 1. The release ZIP; never more than the size GitHub reports. */
  if (!download_to(download, dl_ctx, rel->zip_url, tmp_zip, rel->zip_size, r)) return 0;

  /* 2. Size and SHA-256 as GitHub reports them. */
  if (!pbr_sha256_file(tmp_zip, got, &size)) {
    remove(tmp_zip);
    return fail(r, PBR_UPDATE_ERR_IO, "cannot read the downloaded file");
  }
  if (size != rel->zip_size) {
    remove(tmp_zip);
    snprintf(detail, sizeof detail, "size %lu, expected %lu", size, rel->zip_size);
    return fail(r, PBR_UPDATE_ERR_CHECKSUM, detail);
  }
  if (memcmp(got, rel->digest, sizeof got) != 0) {
    remove(tmp_zip);
    pbr_sha256_hex(got, got_hex);
    pbr_sha256_hex(rel->digest, want_hex);
    snprintf(detail, sizeof detail, "sha256 %.16s..., expected %.16s...", got_hex, want_hex);
    return fail(r, PBR_UPDATE_ERR_CHECKSUM, detail);
  }

  /* 3. The app inside, next to the installed one, and its ELF header. */
  extracted = extract_app(tmp_zip, tmp_app, r);
  remove(tmp_zip);
  if (!extracted) return 0;
  if (!pbr_update_is_app(tmp_app)) {
    remove(tmp_app);
    return fail(r, PBR_UPDATE_ERR_NOT_APP, "not a 32-bit ARM softfp executable");
  }

  /* 4. Replace. The running process keeps its (now unlinked) binary. */
  chmod(tmp_app, 0755); /* no effect on FAT; the firmware mounts it executable */
  if (rename(tmp_app, app_path) != 0) {
    snprintf(detail, sizeof detail, "rename to %.200s: %.80s", app_path, strerror(errno));
    remove(tmp_app);
    return fail(r, PBR_UPDATE_ERR_IO, detail);
  }
  return 1;
}
