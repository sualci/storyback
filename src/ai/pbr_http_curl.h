#ifndef PBR_HTTP_CURL_H
#define PBR_HTTP_CURL_H

#include "ai/pbr_ai.h"

/* libcurl implementation of PbrHttpFn (device build: libcurl 7.82 / NSS from
 * the B300 SDK sysroot). Verifies the server certificate; never disables
 * verification. Response bodies are capped at PBR_HTTP_MAX_BODY. */

#define PBR_HTTP_MAX_BODY (2u * 1024u * 1024u)

typedef struct {
  const char *ca_file; /* optional CURLOPT_CAINFO; NULL or "" = library default */
  /* Optional: nonzero (set from another thread) stops the transfer within
   * about a second, with PBR_HTTP_ERR_CANCELLED. Usually the same flag as
   * PbrAiTransport.cancel. */
  const int *cancel;
  char curl_version[96];
} PbrCurlCtx;

/* Call once per process before any request (curl_global_init). */
int pbr_http_curl_global_init(void);
void pbr_http_curl_global_cleanup(void);

int pbr_http_curl(void *ctx, const char *url, const char *const *headers, const char *body,
                  size_t body_len, long timeout_s, PbrHttpResponse *out);

/* PbrDownloadFn: HTTPS only, follows up to 5 HTTPS redirects (GitHub release
 * files), streams the body to a file instead of memory. */
int pbr_http_curl_download(void *ctx, const char *url, const char *const *headers, const char *path,
                           size_t max_bytes, long timeout_s, PbrHttpResponse *out);

#endif
