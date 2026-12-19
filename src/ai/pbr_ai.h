#ifndef PBR_AI_H
#define PBR_AI_H

#include <stddef.h>

/* Phase 4b: AI provider. No InkView, no libcurl here: the HTTP transport is a
 * function pointer (libcurl on the device, a fake in host tests).
 *
 * Anti-spoiler / privacy contract:
 *  - The provider only receives text that is strictly before the verified
 *    reading position (produced by the EPUB analyzer). Nothing else from the
 *    book is sent: no title, author, file name, path or later text, so the
 *    model is not nudged to "remember" the book from outside knowledge.
 *  - An update also sends the recap saved for an earlier position, which was
 *    itself made only from text before that position.
 *  - When the text is longer than config.max_chars only its last part (the
 *    most recent reading) is sent; the cut is never moved forward.
 *  - The API key never appears in URLs, logs or result messages. */

/* ---------- configuration (key=value file on the device) ---------- */

#define PBR_AI_KEY_MAX 256
#define PBR_AI_MODEL_MAX 96

/* Default model: Google's alias for the current Gemini Flash, so an installed
 * app keeps working when a model version is retired (updates are installed
 * only when the user asks, so old versions stay in use). Configurable to pin a version; a 404 from the API is reported as
 * "model not available". */
#define PBR_AI_DEFAULT_MODEL "gemini-flash-latest"
/* Bytes of read text sent by default (the most recent part): about 80,000
 * words / 115-125k tokens (measured: ~4.4 bytes per token in English, ~4.0 in
 * Spanish). Well inside the 1,048,576-token input limit of the Gemini Flash
 * models. Free-tier rate limits are per project and Google no longer publishes
 * them (AI Studio > Rate limit shows them); a 429 is reported as quota and not
 * retried. */
#define PBR_AI_DEFAULT_MAX_CHARS 500000u
#define PBR_AI_MIN_MAX_CHARS 2000u
#define PBR_AI_MAX_MAX_CHARS 2000000u
#define PBR_AI_DEFAULT_TIMEOUT_S 90L
#define PBR_AI_DEFAULT_ENDPOINT "https://generativelanguage.googleapis.com/v1beta"
#define PBR_AI_DEFAULT_OPENAI_ENDPOINT "https://api.openai.com/v1"

/* Wire protocol of the configured AI service. */
typedef enum {
  PBR_AI_PROVIDER_GEMINI = 0, /* Google Gemini generateContent */
  PBR_AI_PROVIDER_OPENAI      /* OpenAI-compatible /chat/completions (OpenAI,
                                 OpenRouter, Ollama, LM Studio, llama.cpp...) */
} PbrAiProvider;

typedef struct {
  PbrAiProvider provider;
  char api_key[PBR_AI_KEY_MAX]; /* optional for local OpenAI-compatible servers */
  char model[PBR_AI_MODEL_MAX];
  char ca_file[512];      /* optional CA bundle for libcurl; "" = library default */
  char endpoint[256];     /* base URL (https://, or http:// for a local server), no trailing slash */
  int endpoint_set;       /* 1 when config.txt sets `endpoint` explicitly */
  size_t max_chars;       /* bytes of read text sent at most (tail) */
  long timeout_s;         /* per attempt */
  int max_attempts;       /* 1..4, transient errors only */
} PbrAiConfig;

void pbr_ai_config_defaults(PbrAiConfig *c);
/* Parses "key=value" lines ('#' comments, blank lines, CRLF and BOM
 * tolerated). Unknown keys are ignored; out-of-range numbers are clamped.
 * Returns 1 if the file was read (even without api_key), 0 if it could not
 * be opened (then c keeps the defaults). */
int pbr_ai_config_load(PbrAiConfig *c, const char *path);
int pbr_ai_config_parse(PbrAiConfig *c, const char *text);
/* 1 when the configuration is enough to try a request: Gemini needs an
 * api_key; an OpenAI-compatible service needs an api_key or an explicit
 * endpoint (a local server usually needs no key). */
int pbr_ai_config_ready(const PbrAiConfig *c);
/* Host part of the endpoint ("api.openai.com", "192.168.1.5:11434") for texts
 * shown to the user. */
void pbr_ai_endpoint_host(const PbrAiConfig *c, char *out, size_t n);
/* Sets `key` (only "api_key" or "model"; the app no longer edits settings
 * itself, the user edits config.txt) in the config file, keeping every
 * other line and comment. An empty api_key removes it. Creates the file if
 * needed (its folder must exist); atomic write. Returns 1 ok, 0 I/O error,
 * -1 invalid key or value (then nothing is written). */
int pbr_ai_config_set(const char *path, const char *key, const char *value);
/* "AIza...xyz9" style mask for logs; never prints the whole key. */
void pbr_ai_mask_key(const char *key, char *out, size_t n);

/* ---------- transport ---------- */

typedef enum {
  PBR_HTTP_OK = 0,      /* a response with a status code was received */
  PBR_HTTP_ERR_NETWORK, /* DNS, connect, reset */
  PBR_HTTP_ERR_TLS,     /* handshake / certificate verification */
  PBR_HTTP_ERR_TIMEOUT,
  PBR_HTTP_ERR_TOO_LARGE,
  PBR_HTTP_ERR_OTHER,
  PBR_HTTP_ERR_CANCELLED /* the caller's cancel flag stopped the transfer */
} PbrHttpError;

typedef struct {
  PbrHttpError error;
  long status;          /* HTTP status when error == PBR_HTTP_OK */
  char *body;           /* malloc'd, NUL-terminated, owned by the response */
  size_t body_len;
  char detail[256];     /* transport message (never contains the key) */
} PbrHttpResponse;

/* headers: NULL-terminated array of "Name: value". body may be NULL (GET). */
typedef int (*PbrHttpFn)(void *ctx, const char *url, const char *const *headers,
                         const char *body, size_t body_len, long timeout_s,
                         PbrHttpResponse *out);
void pbr_http_response_free(PbrHttpResponse *r);

/* GET `url` into the file `path` (created or truncated), following redirects
 * over HTTPS only, at most max_bytes (PBR_HTTP_ERR_TOO_LARGE beyond). Fills
 * out like PbrHttpFn, with no body: body_len is the number of bytes written.
 * The file holds whatever the server sent, also for a non-200 status; the
 * caller checks the status and removes the file. Used for app updates. */
typedef int (*PbrDownloadFn)(void *ctx, const char *url, const char *const *headers, const char *path,
                             size_t max_bytes, long timeout_s, PbrHttpResponse *out);

/* ---------- result ---------- */

typedef enum {
  PBR_AI_OK = 0,
  PBR_AI_ERR_CONFIG,       /* incomplete or invalid configuration */
  PBR_AI_ERR_INPUT,        /* no text to send */
  PBR_AI_ERR_NETWORK,
  PBR_AI_ERR_TLS,
  PBR_AI_ERR_TIMEOUT,
  PBR_AI_ERR_AUTH,         /* invalid key / permission denied */
  PBR_AI_ERR_QUOTA,        /* 429 RESOURCE_EXHAUSTED */
  PBR_AI_ERR_MODEL,        /* 404: model not available */
  PBR_AI_ERR_BAD_REQUEST,  /* other 4xx */
  PBR_AI_ERR_SERVER,       /* 5xx */
  PBR_AI_ERR_BLOCKED,      /* prompt or answer blocked by safety filters */
  PBR_AI_ERR_TRUNCATED,    /* answer cut by the token limit */
  PBR_AI_ERR_BAD_RESPONSE, /* unparseable / missing fields */
  PBR_AI_ERR_NO_MEMORY,
  PBR_AI_ERR_CANCELLED     /* the user cancelled (PbrAiTransport.cancel); never retried */
} PbrAiStatus;

const char *pbr_ai_status_string(PbrAiStatus s);
/* What the user can do about it, in plain words (for the screen). */
const char *pbr_ai_status_hint(PbrAiStatus s);
/* 1 for errors worth retrying automatically (timeout, network, 5xx). */
int pbr_ai_status_transient(PbrAiStatus s);

#define PBR_AI_MAX_CHARACTERS 12

typedef struct {
  char *name;
  char *role;
} PbrAiCharacter;

typedef struct {
  PbrAiStatus status;
  long http_status;
  char message[300];       /* human-readable detail (English), no secrets */
  int attempts;
  /* Structured recap (only when status == PBR_AI_OK). Owned; free with
   * pbr_ai_result_free(). */
  char *summary;
  char *where_left;
  size_t character_count;
  PbrAiCharacter characters[PBR_AI_MAX_CHARACTERS];
  /* What was sent (for logs / UI). */
  size_t sent_bytes;       /* book text only (not the earlier recap of an update) */
  int sent_truncated;      /* 1 when only the tail of the text was sent */
  int incremental;         /* 1: an update of an earlier recap (pbr_ai_generate_update) */
  long prompt_tokens, output_tokens;
} PbrAiResult;

void pbr_ai_result_free(PbrAiResult *r);

/* ---------- text selection ---------- */

/* Picks the part of `text` that will be sent: the last max_chars bytes,
 * starting on a UTF-8 boundary and, when possible, at a paragraph or word
 * start. Never extends past the end of `text`. */
void pbr_ai_select_tail(const char *text, size_t len, size_t max_chars, size_t *from,
                        int *truncated);

/* ---------- high level (providers: pbr_gemini.h, pbr_openai.h) ---------- */

typedef void (*PbrSleepFn)(void *ctx, unsigned ms);

typedef struct {
  PbrHttpFn http;
  void *http_ctx;
  PbrSleepFn sleep;      /* NULL = no wait between attempts */
  void *sleep_ctx;
  /* Optional (NULL: never cancelled): set to nonzero from another thread to
   * stop the request. Checked before each attempt and after each wait; the
   * transport may check it too and stop a transfer early
   * (PBR_HTTP_ERR_CANCELLED). Read with pbr_ai_cancel_requested(). */
  const int *cancel;
} PbrAiTransport;

/* 1 when *cancel is set (atomic read; NULL counts as not set). */
int pbr_ai_cancel_requested(const int *cancel);

/* Generates a recap of `text` (text already read). Retries transient errors
 * up to config->max_attempts with a short backoff. PBR_AI_ERR_CANCELLED when
 * t->cancel is set before or during the request. Always fills r; returns
 * 1 when r->status == PBR_AI_OK. */
int pbr_ai_generate_recap(const PbrAiConfig *config, const PbrAiTransport *t, const char *text,
                          size_t len, PbrAiResult *r);

/* Like pbr_ai_generate_recap(), but asks the AI to update `earlier`, a recap
 * saved for an earlier position of the same book (pbr_ai_format_recap layout;
 * only its body is sent, see pbr_ai_recap_body_len), with `text`: only the
 * text read since that position. The caller must have proved that the
 * earlier recap's text is an exact prefix of the text read so far
 * (pbr_recap_session_text_since), so nothing past the reader's position is
 * involved. r->incremental is set. PBR_AI_ERR_INPUT for an empty body, or for
 * a text longer than config->max_chars (it is never cut: the earlier recap
 * ends where it starts). */
int pbr_ai_generate_update(const PbrAiConfig *config, const PbrAiTransport *t, const char *earlier,
                           size_t earlier_len, const char *text, size_t len, PbrAiResult *r);

/* Length of a recap written by pbr_ai_format_recap() without the note block
 * at its end (its last paragraph, when every line of it starts with '(', such
 * as how much text was sent) and the blank lines before it; 0 when nothing
 * else is left. */
size_t pbr_ai_recap_body_len(const char *recap, size_t len);

/* Connectivity check that needs no API key: GET <endpoint>/models without
 * credentials (both providers expose it). Any HTTP answer (normally 400/403) proves DNS + TLS +
 * certificate verification work. Returns 1 when an HTTP status was received. */
int pbr_ai_check_connectivity(const PbrAiConfig *config, const PbrAiTransport *t, long *http_status,
                              char *detail, size_t n);

/* Human-readable recap for the screen and the saved recap file. Headings and notes
 * are English; the recap text is in the language of the book. */
void pbr_ai_format_recap(const PbrAiResult *r, char *buf, size_t n);

#endif
