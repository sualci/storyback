#include "ai/pbr_http_curl.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/pbr_buf.h"
#include "common/pbr_version.h"

typedef struct {
  PbrBuf buf;
  int too_large;
} Sink;

static size_t on_data(char *p, size_t size, size_t nmemb, void *user)
{
  Sink *s = (Sink *)user;
  size_t n = size * nmemb;
  if (s->buf.len + n > PBR_HTTP_MAX_BODY) {
    s->too_large = 1;
    return 0; /* aborts the transfer */
  }
  return pbr_buf_append(&s->buf, p, n) ? n : 0;
}

int pbr_http_curl_global_init(void)
{
  return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
}

void pbr_http_curl_global_cleanup(void)
{
  curl_global_cleanup();
}

static PbrHttpError map_curl(CURLcode c)
{
  switch (c) {
    case CURLE_OK: return PBR_HTTP_OK;
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_COULDNT_CONNECT:
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING:
      return PBR_HTTP_ERR_NETWORK;
    case CURLE_OPERATION_TIMEDOUT:
      return PBR_HTTP_ERR_TIMEOUT;
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ENGINE_INITFAILED:
    case CURLE_SSL_ISSUER_ERROR:
      return PBR_HTTP_ERR_TLS;
    case CURLE_WRITE_ERROR:
      return PBR_HTTP_ERR_TOO_LARGE;
    case CURLE_ABORTED_BY_CALLBACK:
      return PBR_HTTP_ERR_CANCELLED;
    default:
      return PBR_HTTP_ERR_OTHER;
  }
}

/* libcurl calls it about once a second even while it only waits for the
 * answer; nonzero aborts the transfer (CURLE_ABORTED_BY_CALLBACK). */
static int on_progress(void *user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow)
{
  (void)dltotal;
  (void)dlnow;
  (void)ultotal;
  (void)ulnow;
  return pbr_ai_cancel_requested((const int *)user);
}

static int append_header(struct curl_slist **list, const char *header)
{
  struct curl_slist *n = curl_slist_append(*list, header);
  if (!n) return 0;
  *list = n;
  return 1;
}

/* A handle with what every request shares: URL, all the headers (or none is
 * sent: one may carry the API key, never drop it silently) plus `extra`,
 * timeouts, TLS checks, User-Agent, the optional CA file. NULL (out filled)
 * on failure; otherwise free *hl after curl_easy_cleanup. */
static CURL *open_handle(PbrCurlCtx *cc, const char *url, const char *const *headers, const char *extra,
                         long timeout_s, char *errbuf, struct curl_slist **hl, PbrHttpResponse *out)
{
  CURL *h;
  size_t i;

  *hl = NULL;
  errbuf[0] = 0;
  if (cc && !cc->curl_version[0]) snprintf(cc->curl_version, sizeof cc->curl_version, "%s", curl_version());
  if (!(h = curl_easy_init())) {
    out->error = PBR_HTTP_ERR_OTHER;
    snprintf(out->detail, sizeof out->detail, "curl_easy_init failed");
    return NULL;
  }
  for (i = 0; headers && headers[i]; i++) {
    if (!append_header(hl, headers[i])) break;
  }
  if ((headers && headers[i]) || (extra && !append_header(hl, extra))) {
    curl_slist_free_all(*hl);
    curl_easy_cleanup(h);
    out->error = PBR_HTTP_ERR_OTHER;
    snprintf(out->detail, sizeof out->detail, "out of memory for the headers");
    return NULL;
  }
  curl_easy_setopt(h, CURLOPT_URL, url);
  curl_easy_setopt(h, CURLOPT_HTTPHEADER, *hl);
  curl_easy_setopt(h, CURLOPT_ERRORBUFFER, errbuf);
  curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(h, CURLOPT_TIMEOUT, timeout_s > 0 ? timeout_s : 60L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(h, CURLOPT_USERAGENT, "StoryBack/" STORYBACK_VERSION);
  if (cc && cc->ca_file && cc->ca_file[0]) curl_easy_setopt(h, CURLOPT_CAINFO, cc->ca_file);
  if (cc && cc->cancel) {
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(h, CURLOPT_XFERINFODATA, (void *)cc->cancel);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
  }
  return h;
}

/* Runs the request and frees the handle and the header list. */
static CURLcode perform(CURL *h, struct curl_slist *hl, long *status)
{
  CURLcode rc = curl_easy_perform(h);
  curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, status);
  curl_easy_cleanup(h);
  curl_slist_free_all(hl);
  return rc;
}

/* "curl N: message"; errbuf/curl_easy_strerror never contain request headers (the key). */
static void curl_detail(PbrHttpResponse *out, CURLcode rc, const char *errbuf, const char *suffix)
{
  snprintf(out->detail, sizeof out->detail, "curl %d: %s%s", (int)rc, errbuf[0] ? errbuf : curl_easy_strerror(rc),
           suffix);
}

int pbr_http_curl(void *ctx, const char *url, const char *const *headers, const char *body,
                  size_t body_len, long timeout_s, PbrHttpResponse *out)
{
  CURL *h;
  struct curl_slist *hl;
  Sink sink;
  CURLcode rc;
  char errbuf[CURL_ERROR_SIZE];
  long status = 0;

  memset(out, 0, sizeof *out);
  memset(&sink, 0, sizeof sink);
  /* "Expect:" avoids 100-continue round trips on big bodies. */
  if (!(h = open_handle((PbrCurlCtx *)ctx, url, headers, "Expect:", timeout_s, errbuf, &hl, out))) return 0;
  curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_data);
  curl_easy_setopt(h, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 0L);
  /* http:// is accepted for AI servers on the home network (endpoint in
   * config.txt); redirects stay off, so a request never changes protocol. */
  curl_easy_setopt(h, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTPS | CURLPROTO_HTTP));
  curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, ""); /* gzip if available */
  if (body) {
    curl_easy_setopt(h, CURLOPT_POST, 1L);
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_len);
  }

  rc = perform(h, hl, &status);
  if (rc != CURLE_OK) {
    out->error = sink.too_large ? PBR_HTTP_ERR_TOO_LARGE : map_curl(rc);
    curl_detail(out, rc, errbuf, "");
    pbr_buf_free(&sink.buf);
    return 0;
  }
  out->error = PBR_HTTP_OK;
  out->status = status;
  if (!sink.buf.p && !pbr_buf_reserve(&sink.buf, 0)) {
    out->error = PBR_HTTP_ERR_OTHER;
    snprintf(out->detail, sizeof out->detail, "out of memory");
    return 0;
  }
  sink.buf.p[sink.buf.len] = 0;
  out->body = sink.buf.p;
  out->body_len = sink.buf.len;
  return 1;
}

/* ---------- download to a file (app updates) ---------- */

typedef struct {
  FILE *f;
  size_t written, max;
  int too_large, write_failed;
} FileSink;

static size_t on_file_data(char *p, size_t size, size_t nmemb, void *user)
{
  FileSink *s = (FileSink *)user;
  size_t n = size * nmemb;
  if (s->written + n > s->max) {
    s->too_large = 1;
    return 0; /* aborts the transfer */
  }
  if (fwrite(p, 1, n, s->f) != n) {
    s->write_failed = 1;
    return 0;
  }
  s->written += n;
  return n;
}

int pbr_http_curl_download(void *ctx, const char *url, const char *const *headers, const char *path,
                           size_t max_bytes, long timeout_s, PbrHttpResponse *out)
{
  CURL *h;
  struct curl_slist *hl;
  FileSink sink;
  CURLcode rc;
  char errbuf[CURL_ERROR_SIZE];
  long status = 0;
  int closed;

  memset(out, 0, sizeof *out);
  memset(&sink, 0, sizeof sink);
  sink.max = max_bytes;
  if (!(h = open_handle((PbrCurlCtx *)ctx, url, headers, NULL, timeout_s, errbuf, &hl, out))) return 0;
  if (!(sink.f = fopen(path, "wb"))) {
    curl_easy_cleanup(h);
    curl_slist_free_all(hl);
    out->error = PBR_HTTP_ERR_OTHER;
    snprintf(out->detail, sizeof out->detail, "cannot create %s", path);
    return 0;
  }
  curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_file_data);
  curl_easy_setopt(h, CURLOPT_WRITEDATA, &sink);
  /* A stalled transfer (under 1 KB/s for 15 s) gives up early instead of
   * keeping the busy screen up until the timeout. */
  curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 1024L);
  curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 15L);
  /* GitHub serves release files through a redirect to its download host.
   * HTTPS only, for the first request and every redirect. */
  curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(h, CURLOPT_MAXREDIRS, 5L);
  curl_easy_setopt(h, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
  curl_easy_setopt(h, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);

  rc = perform(h, hl, &status);
  closed = fclose(sink.f) == 0;
  if (rc != CURLE_OK) {
    out->error = sink.write_failed ? PBR_HTTP_ERR_OTHER : sink.too_large ? PBR_HTTP_ERR_TOO_LARGE : map_curl(rc);
    curl_detail(out, rc, errbuf, sink.write_failed ? " (cannot write the file)" : "");
    return 0;
  }
  if (!closed) {
    out->error = PBR_HTTP_ERR_OTHER;
    snprintf(out->detail, sizeof out->detail, "cannot write %s", path);
    return 0;
  }
  out->error = PBR_HTTP_OK;
  out->status = status;
  out->body_len = sink.written;
  return 1;
}
