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
    default:
      return PBR_HTTP_ERR_OTHER;
  }
}

static int append_header(struct curl_slist **list, const char *header)
{
  struct curl_slist *n = curl_slist_append(*list, header);
  if (!n) return 0;
  *list = n;
  return 1;
}

int pbr_http_curl(void *ctx, const char *url, const char *const *headers, const char *body,
                  size_t body_len, long timeout_s, PbrHttpResponse *out)
{
  PbrCurlCtx *cc = (PbrCurlCtx *)ctx;
  CURL *h;
  struct curl_slist *hl = NULL;
  Sink sink;
  CURLcode rc;
  char errbuf[CURL_ERROR_SIZE];
  long status = 0;
  size_t i;

  memset(out, 0, sizeof *out);
  memset(&sink, 0, sizeof sink);
  errbuf[0] = 0;
  if (cc && !cc->curl_version[0]) snprintf(cc->curl_version, sizeof cc->curl_version, "%s", curl_version());

  if (!(h = curl_easy_init())) {
    out->error = PBR_HTTP_ERR_OTHER;
    snprintf(out->detail, sizeof out->detail, "curl_easy_init failed");
    return 0;
  }
  /* Every header is required (one carries the API key): never send a request
   * with some of them silently dropped. "Expect:" avoids 100-continue round
   * trips on big bodies. */
  for (i = 0; headers && headers[i]; i++) {
    if (!append_header(&hl, headers[i])) break;
  }
  if ((headers && headers[i]) || !append_header(&hl, "Expect:")) {
    curl_slist_free_all(hl);
    curl_easy_cleanup(h);
    out->error = PBR_HTTP_ERR_OTHER;
    snprintf(out->detail, sizeof out->detail, "out of memory for the headers");
    return 0;
  }

  curl_easy_setopt(h, CURLOPT_URL, url);
  curl_easy_setopt(h, CURLOPT_HTTPHEADER, hl);
  curl_easy_setopt(h, CURLOPT_ERRORBUFFER, errbuf);
  curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_data);
  curl_easy_setopt(h, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(h, CURLOPT_TIMEOUT, timeout_s > 0 ? timeout_s : 60L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 0L);
  /* http:// is accepted for AI servers on the home network (endpoint in
   * config.txt); redirects stay off, so a request never changes protocol. */
  curl_easy_setopt(h, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTPS | CURLPROTO_HTTP));
  curl_easy_setopt(h, CURLOPT_USERAGENT, "StoryBack/" STORYBACK_VERSION);
  curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, ""); /* gzip if available */
  if (cc && cc->ca_file && cc->ca_file[0]) curl_easy_setopt(h, CURLOPT_CAINFO, cc->ca_file);
  if (body) {
    curl_easy_setopt(h, CURLOPT_POST, 1L);
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_len);
  }

  rc = curl_easy_perform(h);
  curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
  curl_easy_cleanup(h);
  curl_slist_free_all(hl);

  if (rc != CURLE_OK) {
    out->error = sink.too_large ? PBR_HTTP_ERR_TOO_LARGE : map_curl(rc);
    /* errbuf/curl_easy_strerror never contain request headers (the key). */
    snprintf(out->detail, sizeof out->detail, "curl %d: %s", (int)rc,
             errbuf[0] ? errbuf : curl_easy_strerror(rc));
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
