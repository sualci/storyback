#include "ai/pbr_ai.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai/pbr_gemini.h"
#include "ai/pbr_openai.h"
#include "common/pbr_buf.h"
#include "common/pbr_i18n.h"
#include "common/pbr_text.h"
#include "common/pbr_utf8.h"

/* ---------- configuration ---------- */

void pbr_ai_config_defaults(PbrAiConfig *c)
{
  memset(c, 0, sizeof *c);
  snprintf(c->model, sizeof c->model, "%s", PBR_AI_DEFAULT_MODEL);
  snprintf(c->endpoint, sizeof c->endpoint, "%s", PBR_AI_DEFAULT_ENDPOINT);
  c->max_chars = PBR_AI_DEFAULT_MAX_CHARS;
  c->timeout_s = PBR_AI_DEFAULT_TIMEOUT_S;
  c->max_attempts = 2;
}

static char *trim(char *s)
{
  char *e;
  while (*s == ' ' || *s == '\t') s++;
  e = s + strlen(s);
  while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
  /* Optional surrounding quotes. */
  if (e - s >= 2 && ((s[0] == '"' && e[-1] == '"') || (s[0] == '\'' && e[-1] == '\''))) {
    e[-1] = 0;
    s++;
  }
  return s;
}

static int parse_long(const char *v, long *out)
{
  long n = 0;
  if (!*v) return 0;
  for (; *v; v++) {
    if (*v < '0' || *v > '9' || n > 100000000L) return 0;
    n = n * 10 + (*v - '0');
  }
  *out = n;
  return 1;
}

static int valid_model(const char *m)
{
  if (!*m) return 0;
  for (; *m; m++)
    if (!isalnum((unsigned char)*m) && *m != '-' && *m != '.' && *m != '_' && *m != ':' && *m != '/') return 0;
  return 1; /* ':' and '/' cover names like "llama3:8b" or "meta-llama/llama-3-70b" */
}

static int valid_key(const char *k)
{
  if (!*k) return 0;
  for (; *k; k++)
    if ((unsigned char)*k <= 0x20 || (unsigned char)*k >= 0x7F) return 0;
  return 1;
}

int pbr_ai_config_parse(PbrAiConfig *c, const char *text)
{
  const char *p = text;
  int model_set = 0;
  if (!text) return 0;
  if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
  while (*p) {
    char line[1024];
    size_t n = strcspn(p, "\n");
    char *k, *v, *eq;
    long num;
    if (n >= sizeof line) n = sizeof line - 1;
    memcpy(line, p, n);
    line[n] = 0;
    p += strcspn(p, "\n");
    if (*p) p++;
    k = trim(line);
    if (!*k || *k == '#' || *k == ';') continue;
    if (!(eq = strchr(k, '='))) continue;
    *eq = 0;
    v = trim(eq + 1);
    k = trim(k);
    if (strcmp(k, "api_key") == 0) {
      if (valid_key(v)) snprintf(c->api_key, sizeof c->api_key, "%s", v);
      else c->api_key[0] = 0;
    } else if (strcmp(k, "provider") == 0) {
      if (strcmp(v, "gemini") == 0) c->provider = PBR_AI_PROVIDER_GEMINI;
      else if (strcmp(v, "openai") == 0) c->provider = PBR_AI_PROVIDER_OPENAI;
    } else if (strcmp(k, "model") == 0) {
      if (valid_model(v) && strlen(v) < sizeof c->model) {
        snprintf(c->model, sizeof c->model, "%s", v);
        model_set = 1;
      }
    } else if (strcmp(k, "max_chars") == 0 && parse_long(v, &num)) {
      if ((unsigned long)num < PBR_AI_MIN_MAX_CHARS) num = (long)PBR_AI_MIN_MAX_CHARS;
      if ((unsigned long)num > PBR_AI_MAX_MAX_CHARS) num = (long)PBR_AI_MAX_MAX_CHARS;
      c->max_chars = (size_t)num;
    } else if (strcmp(k, "timeout") == 0 && parse_long(v, &num)) {
      c->timeout_s = num < 10 ? 10 : num > 600 ? 600 : num;
    } else if (strcmp(k, "attempts") == 0 && parse_long(v, &num)) {
      c->max_attempts = num < 1 ? 1 : num > 4 ? 4 : (int)num;
    } else if (strcmp(k, "ca_file") == 0) {
      snprintf(c->ca_file, sizeof c->ca_file, "%s", v);
    } else if (strcmp(k, "endpoint") == 0) {
      size_t l = strlen(v);
      /* https:// anywhere; plain http:// is for a server on the home network. */
      if ((strncmp(v, "https://", 8) == 0 || strncmp(v, "http://", 7) == 0) && l < sizeof c->endpoint) {
        snprintf(c->endpoint, sizeof c->endpoint, "%s", v);
        while (l > 8 && c->endpoint[l - 1] == '/') c->endpoint[--l] = 0;
        c->endpoint_set = 1;
      }
    }
  }
  /* Defaults that depend on the provider, whatever the order of the lines. */
  if (c->provider == PBR_AI_PROVIDER_OPENAI) {
    if (!c->endpoint_set) snprintf(c->endpoint, sizeof c->endpoint, "%s", PBR_AI_DEFAULT_OPENAI_ENDPOINT);
    if (!model_set) c->model[0] = 0; /* no sensible universal default: must be configured */
  }
  return 1;
}

int pbr_ai_config_ready(const PbrAiConfig *c)
{
  if (!c) return 0;
  if (c->provider == PBR_AI_PROVIDER_OPENAI) return c->model[0] && (c->api_key[0] || c->endpoint_set);
  return c->api_key[0] != 0;
}

void pbr_ai_endpoint_host(const PbrAiConfig *c, char *out, size_t n)
{
  const char *p = c->endpoint;
  size_t l;
  if (!n) return;
  if (strncmp(p, "https://", 8) == 0) p += 8;
  else if (strncmp(p, "http://", 7) == 0) p += 7;
  l = strcspn(p, "/");
  if (l >= n) l = n - 1;
  memcpy(out, p, l);
  out[l] = 0;
}

int pbr_ai_config_load(PbrAiConfig *c, const char *path)
{
  FILE *f;
  char buf[8192];
  size_t n;
  int ok;
  pbr_ai_config_defaults(c);
  if (!path || !(f = fopen(path, "rb"))) return 0;
  n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  buf[n] = 0;
  ok = pbr_ai_config_parse(c, buf);
  memset(buf, 0, sizeof buf); /* holds the API key */
  return ok;
}

/* Key of a "key = value" line, or "" for blank lines and comments. */
static void line_key(const char *line, size_t n, char *key, size_t key_n)
{
  char tmp[1024], *k, *eq;
  if (n >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
      (unsigned char)line[2] == 0xBF) {
    line += 3; /* BOM */
    n -= 3;
  }
  if (n >= sizeof tmp) n = sizeof tmp - 1;
  memcpy(tmp, line, n);
  tmp[n] = 0;
  key[0] = 0;
  k = trim(tmp);
  if (!*k || *k == '#' || *k == ';' || !(eq = strchr(k, '='))) return;
  *eq = 0;
  snprintf(key, key_n, "%s", trim(k));
}

int pbr_ai_config_set(const char *path, const char *key, const char *value)
{
  PbrBuf in = {0, 0, 0}, out = {0, 0, 0};
  char tmp[1100], k[64], chunk[4096];
  size_t n, pos = 0;
  int written = 0, ok = 1, removing;
  FILE *f;

  if (!path || !key || !value || strlen(value) >= PBR_AI_KEY_MAX) return -1;
  if (strcmp(key, "api_key") == 0) {
    if (*value && !valid_key(value)) return -1;
  } else if (strcmp(key, "model") == 0) {
    if (!valid_model(value) || strlen(value) >= PBR_AI_MODEL_MAX) return -1;
  } else {
    return -1;
  }
  if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return 0;
  removing = !*value;

  if ((f = fopen(path, "rb")) != NULL) {
    while (ok && (n = fread(chunk, 1, sizeof chunk, f)) > 0)
      ok = in.len + n <= 65536 && pbr_buf_append(&in, chunk, n);
    fclose(f);
  }
  /* Every line is kept except those setting `key`: the first becomes the new
   * value, later ones are dropped (they would override it). */
  while (ok && pos < in.len) {
    size_t end = pos, next;
    while (end < in.len && in.p[end] != '\n') end++;
    next = end < in.len ? end + 1 : end;
    line_key(in.p + pos, end - pos, k, sizeof k);
    if (strcmp(k, key) != 0) {
      ok = pbr_buf_append(&out, in.p + pos, next - pos);
    } else if (!written && !removing) {
      ok = pbr_buf_append(&out, key, strlen(key)) && pbr_buf_putc(&out, '=') &&
           pbr_buf_append(&out, value, strlen(value)) && pbr_buf_putc(&out, '\n');
      written = 1;
    }
    pos = next;
  }
  if (ok && !written && !removing) {
    if (out.len && out.p[out.len - 1] != '\n') ok = pbr_buf_putc(&out, '\n');
    ok = ok && pbr_buf_append(&out, key, strlen(key)) && pbr_buf_putc(&out, '=') &&
         pbr_buf_append(&out, value, strlen(value)) && pbr_buf_putc(&out, '\n');
  }
  if (ok && (f = fopen(tmp, "wb")) != NULL) {
    ok = (out.len == 0 || fwrite(out.p, 1, out.len, f) == out.len);
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(tmp, path) != 0) {
      remove(tmp);
      ok = 0;
    }
  } else {
    ok = 0;
  }
  /* The buffers may hold the key: wipe before freeing. */
  if (in.p) memset(in.p, 0, in.cap);
  if (out.p) memset(out.p, 0, out.cap);
  pbr_buf_free(&in);
  pbr_buf_free(&out);
  return ok;
}

void pbr_ai_mask_key(const char *key, char *out, size_t n)
{
  size_t l = key ? strlen(key) : 0;
  if (!n) return;
  if (l == 0) snprintf(out, n, "(no key)");
  else if (l < 12) snprintf(out, n, "*** (%lu characters)", (unsigned long)l);
  else snprintf(out, n, "%.4s...%s (%lu characters)", key, key + l - 4, (unsigned long)l);
}

/* ---------- statuses ---------- */

const char *pbr_ai_status_string(PbrAiStatus s)
{
  switch (s) {
    case PBR_AI_OK: return "ok";
    case PBR_AI_ERR_CONFIG: return "incomplete configuration";
    case PBR_AI_ERR_INPUT: return "no read text to send";
    case PBR_AI_ERR_NETWORK: return "cannot reach the server";
    case PBR_AI_ERR_TLS: return "secure connection failed (TLS/certificates)";
    case PBR_AI_ERR_TIMEOUT: return "timed out";
    case PBR_AI_ERR_AUTH: return "invalid API key or permission denied";
    case PBR_AI_ERR_QUOTA: return "quota or rate limit exceeded";
    case PBR_AI_ERR_MODEL: return "model not available";
    case PBR_AI_ERR_BAD_REQUEST: return "request rejected";
    case PBR_AI_ERR_SERVER: return "temporary server error";
    case PBR_AI_ERR_BLOCKED: return "answer blocked by the provider's filters";
    case PBR_AI_ERR_TRUNCATED: return "incomplete answer (token limit)";
    case PBR_AI_ERR_BAD_RESPONSE: return "invalid response";
    case PBR_AI_ERR_NO_MEMORY: return "out of memory";
    case PBR_AI_ERR_CANCELLED: return "cancelled";
  }
  return "unknown error";
}

const char *pbr_ai_status_hint(PbrAiStatus s)
{
  /* Settings live in config.txt (not in the app), so every hint points there. */
  switch (s) {
    case PBR_AI_OK: return "";
    case PBR_AI_ERR_CONFIG: return pbr_tr(PBR_S_HINT_CONFIG);
    case PBR_AI_ERR_INPUT: return pbr_tr(PBR_S_HINT_INPUT);
    case PBR_AI_ERR_NETWORK: return pbr_tr(PBR_S_HINT_NETWORK);
    case PBR_AI_ERR_TLS: return pbr_tr(PBR_S_HINT_TLS);
    case PBR_AI_ERR_TIMEOUT: return pbr_tr(PBR_S_HINT_TIMEOUT);
    case PBR_AI_ERR_AUTH: return pbr_tr(PBR_S_HINT_AUTH);
    case PBR_AI_ERR_QUOTA: return pbr_tr(PBR_S_HINT_QUOTA);
    case PBR_AI_ERR_MODEL: return pbr_tr(PBR_S_HINT_MODEL);
    case PBR_AI_ERR_BAD_REQUEST: return pbr_tr(PBR_S_HINT_BAD_REQUEST);
    case PBR_AI_ERR_SERVER: return pbr_tr(PBR_S_HINT_SERVER);
    case PBR_AI_ERR_BLOCKED: return pbr_tr(PBR_S_HINT_BLOCKED);
    case PBR_AI_ERR_TRUNCATED:
    case PBR_AI_ERR_BAD_RESPONSE: return pbr_tr(PBR_S_HINT_BAD_RESPONSE);
    case PBR_AI_ERR_NO_MEMORY: return pbr_tr(PBR_S_HINT_NO_MEMORY);
    case PBR_AI_ERR_CANCELLED: return ""; /* the user asked for it: nothing to fix */
  }
  return pbr_tr(PBR_S_HINT_DEFAULT);
}
int pbr_ai_status_transient(PbrAiStatus s)
{
  return s == PBR_AI_ERR_NETWORK || s == PBR_AI_ERR_TIMEOUT || s == PBR_AI_ERR_SERVER;
}

void pbr_http_response_free(PbrHttpResponse *r)
{
  if (!r) return;
  free(r->body);
  r->body = NULL;
  r->body_len = 0;
}

void pbr_ai_result_free(PbrAiResult *r)
{
  size_t i;
  if (!r) return;
  free(r->summary);
  free(r->where_left);
  for (i = 0; i < r->character_count; i++) {
    free(r->characters[i].name);
    free(r->characters[i].role);
  }
  r->summary = r->where_left = NULL;
  r->character_count = 0;
}

/* ---------- text selection ---------- */

void pbr_ai_select_tail(const char *text, size_t len, size_t max_chars, size_t *from, int *truncated)
{
  size_t f, limit, i;
  *from = 0;
  *truncated = 0;
  if (!text || len <= max_chars) return;
  *truncated = 1;
  f = pbr_utf8_tail_start(text, len, max_chars);
  /* Prefer starting at a paragraph, else at a word (moving forward only:
   * sends slightly less text, never text after the cut). */
  limit = f + 4000 < len ? f + 4000 : len;
  for (i = f; i < limit; i++)
    if (text[i] == '\n') { *from = i + 1 < len ? i + 1 : f; return; }
  limit = f + 200 < len ? f + 200 : len;
  for (i = f; i < limit; i++)
    if (text[i] == ' ') { *from = i + 1 < len ? i + 1 : f; return; }
  *from = f;
}

/* ---------- high level ---------- */

static void set_msg(PbrAiResult *r, PbrAiStatus st, const char *fmt, const char *detail)
{
  r->status = st;
  snprintf(r->message, sizeof r->message, fmt, detail ? detail : "");
}

static PbrAiStatus map_transport(PbrHttpError e)
{
  switch (e) {
    case PBR_HTTP_ERR_NETWORK: return PBR_AI_ERR_NETWORK;
    case PBR_HTTP_ERR_TLS: return PBR_AI_ERR_TLS;
    case PBR_HTTP_ERR_TIMEOUT: return PBR_AI_ERR_TIMEOUT;
    case PBR_HTTP_ERR_TOO_LARGE: return PBR_AI_ERR_BAD_RESPONSE;
    case PBR_HTTP_ERR_CANCELLED: return PBR_AI_ERR_CANCELLED;
    default: return PBR_AI_ERR_NETWORK;
  }
}

int pbr_ai_cancel_requested(const int *cancel)
{
  return cancel && __atomic_load_n(cancel, __ATOMIC_SEQ_CST) != 0;
}

static int cancelled(const PbrAiTransport *t, PbrAiResult *r)
{
  if (!pbr_ai_cancel_requested(t->cancel)) return 0;
  set_msg(r, PBR_AI_ERR_CANCELLED, "cancelled by the user%s", NULL);
  return 1;
}

static int generate(const PbrAiConfig *config, const PbrAiTransport *t, const char *earlier,
                    size_t earlier_len, const char *text, size_t len, PbrAiResult *r)
{
  char url[512], key_header[PBR_AI_KEY_MAX + 32];
  const char *headers[3];
  int openai = config && config->provider == PBR_AI_PROVIDER_OPENAI;
  char *body;
  size_t body_len = 0, from;
  int truncated, attempt;

  memset(r, 0, sizeof *r);
  if (!pbr_ai_config_ready(config)) {
    set_msg(r, PBR_AI_ERR_CONFIG, "the AI service is not configured in config.txt%s", NULL);
    return 0;
  }
  if (!t || !t->http) {
    set_msg(r, PBR_AI_ERR_CONFIG, "no HTTP transport%s", NULL);
    return 0;
  }
  if (!text || len == 0) {
    set_msg(r, PBR_AI_ERR_INPUT, "no read text to send%s", NULL);
    return 0;
  }

  pbr_ai_select_tail(text, len, config->max_chars, &from, &truncated);
  body = openai ? pbr_openai_build_request(config->model, earlier, earlier_len, text + from, len - from,
                                           truncated, &body_len)
                : pbr_gemini_build_request(earlier, earlier_len, text + from, len - from, truncated, &body_len);
  if (!body) {
    set_msg(r, PBR_AI_ERR_NO_MEMORY, "out of memory while preparing the request%s", NULL);
    return 0;
  }
  headers[0] = "Content-Type: application/json; charset=utf-8";
  key_header[0] = 0;
  if (openai) {
    snprintf(url, sizeof url, "%s/chat/completions", config->endpoint);
    if (config->api_key[0]) snprintf(key_header, sizeof key_header, "Authorization: Bearer %s", config->api_key);
  } else {
    snprintf(url, sizeof url, "%s/models/%s:generateContent", config->endpoint, config->model);
    snprintf(key_header, sizeof key_header, "x-goog-api-key: %s", config->api_key);
  }
  headers[1] = key_header[0] ? key_header : NULL; /* local servers often need no key */
  headers[2] = NULL;

  for (attempt = 1; attempt <= (config->max_attempts < 1 ? 1 : config->max_attempts); attempt++) {
    PbrHttpResponse resp;

    memset(&resp, 0, sizeof resp);
    if (attempt > 1 && t->sleep) t->sleep(t->sleep_ctx, 2000u * (unsigned)(attempt - 1));
    pbr_ai_result_free(r);
    memset(r, 0, sizeof *r);
    r->sent_bytes = len - from;
    r->sent_truncated = truncated;
    r->incremental = earlier != NULL;
    r->attempts = attempt - 1; /* requests sent so far */
    if (cancelled(t, r)) break; /* also after the wait above */
    r->attempts = attempt;

    t->http(t->http_ctx, url, headers, body, body_len, config->timeout_s, &resp);
    if (resp.error != PBR_HTTP_OK) {
      set_msg(r, map_transport(resp.error), "%s", resp.detail[0] ? resp.detail : NULL);
      if (!r->message[0]) snprintf(r->message, sizeof r->message, "%s", pbr_ai_status_string(r->status));
    } else {
      if (openai) pbr_openai_parse_response(resp.status, resp.body, resp.body_len, r);
      else pbr_gemini_parse_response(resp.status, resp.body, resp.body_len, r);
    }
    pbr_http_response_free(&resp);
    /* Cancelled meanwhile: a failure (the aborted transfer, or any other) is
     * the cancellation, never retried. A full answer is left to the caller. */
    if (r->status != PBR_AI_OK && pbr_ai_cancel_requested(t->cancel)) {
      pbr_ai_result_free(r);
      cancelled(t, r);
    }
    if (r->status == PBR_AI_OK || !pbr_ai_status_transient(r->status)) break;
  }

  /* Do not leave the key in memory longer than needed. */
  memset(key_header, 0, sizeof key_header);
  free(body);
  return r->status == PBR_AI_OK;
}

int pbr_ai_generate_recap(const PbrAiConfig *config, const PbrAiTransport *t, const char *text,
                          size_t len, PbrAiResult *r)
{
  return generate(config, t, NULL, 0, text, len, r);
}

int pbr_ai_generate_update(const PbrAiConfig *config, const PbrAiTransport *t, const char *earlier,
                           size_t earlier_len, const char *text, size_t len, PbrAiResult *r)
{
  /* The earlier recap ends where `text` starts: cutting text would leave a gap. */
  if (!earlier || !pbr_ai_recap_body_len(earlier, earlier_len) || (config && len > config->max_chars)) {
    memset(r, 0, sizeof *r);
    set_msg(r, PBR_AI_ERR_INPUT, "no earlier recap to update, or more new text than max_chars%s", NULL);
    return 0;
  }
  return generate(config, t, earlier, earlier_len, text, len, r);
}

int pbr_ai_check_connectivity(const PbrAiConfig *config, const PbrAiTransport *t, long *http_status,
                              char *detail, size_t n)
{
  char url[512];
  const char *headers[1] = {NULL};
  PbrHttpResponse resp;
  int ok;

  if (http_status) *http_status = 0;
  if (n) detail[0] = 0;
  if (!config || !t || !t->http) return 0;
  snprintf(url, sizeof url, "%s/models", config->endpoint);
  memset(&resp, 0, sizeof resp);
  t->http(t->http_ctx, url, headers, NULL, 0, config->timeout_s < 30 ? config->timeout_s : 30, &resp);
  ok = resp.error == PBR_HTTP_OK && resp.status > 0;
  if (http_status) *http_status = resp.status;
  if (n) {
    if (ok) snprintf(detail, n, "HTTP %ld received from the server", resp.status);
    else snprintf(detail, n, "%s%s%s", pbr_ai_status_string(map_transport(resp.error)),
                  resp.detail[0] ? ": " : "", resp.detail);
  }
  pbr_http_response_free(&resp);
  return ok;
}

static int is_blank(char c) { return c == '\n' || c == '\r' || c == ' '; }

size_t pbr_ai_recap_body_len(const char *recap, size_t len)
{
  size_t start, i;
  while (len && is_blank(recap[len - 1])) len--;
  /* The last paragraph (after the last blank line) is the note block when
   * every one of its lines starts with '('. */
  start = len;
  while (start > 0 && !(recap[start - 1] == '\n' && start >= 2 && recap[start - 2] == '\n')) start--;
  for (i = start; i < len; i++) {
    if (recap[i] != '(') return len;
    while (i < len && recap[i] != '\n') i++;
  }
  while (start && is_blank(recap[start - 1])) start--;
  return start;
}

void pbr_ai_format_recap(const PbrAiResult *r, char *buf, size_t n)
{
  PbrText t;
  size_t i;
  if (!pbr_text_init(&t, buf, n)) return;
  if (r->status != PBR_AI_OK) {
    pbr_text_addf(&t, "ERROR: %s\n", pbr_ai_status_string(r->status));
    if (r->message[0]) pbr_text_addf(&t, "%s\n", r->message);
    if (r->http_status)
      pbr_text_addf(&t, "(HTTP %ld, %d attempt%s)\n", r->http_status, r->attempts,
                    r->attempts == 1 ? "" : "s");
    return;
  }
  pbr_text_addf(&t, "SUMMARY\n%s\n", r->summary ? r->summary : "");
  if (r->character_count) {
    pbr_text_addf(&t, "\nCHARACTERS\n");
    for (i = 0; i < r->character_count; i++)
      pbr_text_addf(&t, "- %s: %s\n", r->characters[i].name, r->characters[i].role);
  }
  if (r->where_left && r->where_left[0])
    pbr_text_addf(&t, "\nWHERE YOU LEFT OFF\n%s\n", r->where_left);
  pbr_text_addf(&t, "\n");
  pbr_text_addf(&t, pbr_tr(r->incremental ? PBR_S_RECAP_UPDATED_NOTE : PBR_S_RECAP_SENT_NOTE),
                (unsigned long)((r->sent_bytes + 1023) / 1024),
                r->sent_truncated ? pbr_tr(PBR_S_RECAP_FINAL_PART) : "");
  pbr_text_addf(&t, "\n");
}
