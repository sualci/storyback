/* Host tests for Phase 4b (src/ai): JSON reader/writer, configuration,
 * text selection, Gemini request/response handling and retry policy.
 * The HTTP transport is a fake that replays canned responses, so no network
 * or API key is needed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai/pbr_ai.h"
#include "ai/pbr_gemini.h"
#include "ai/pbr_openai.h"
#include "common/pbr_json.h"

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

#define CHECK_STATUS(expected, actual)                                      \
  do {                                                                      \
    PbrAiStatus e_ = (expected), a_ = (actual);                             \
    g_checks++;                                                             \
    if (e_ != a_) {                                                         \
      g_failures++;                                                         \
      printf("FAIL %s:%d: expected '%s' got '%s'\n", __FILE__, __LINE__,    \
             pbr_ai_status_string(e_), pbr_ai_status_string(a_));           \
    }                                                                       \
  } while (0)

/* ---------- fake transport ---------- */

typedef struct {
  PbrHttpError error;
  long status;
  const char *body;
} Canned;

typedef struct {
  const Canned *replies;
  int count, calls, sleeps;
  char last_url[512];
  char last_headers[1024];
  char *last_body;
} Fake;

static int fake_http(void *ctx, const char *url, const char *const *headers, const char *body,
                     size_t body_len, long timeout_s, PbrHttpResponse *out)
{
  Fake *f = (Fake *)ctx;
  const Canned *c = &f->replies[f->calls < f->count ? f->calls : f->count - 1];
  size_t i;
  (void)timeout_s;
  f->calls++;
  snprintf(f->last_url, sizeof f->last_url, "%s", url);
  f->last_headers[0] = 0;
  for (i = 0; headers && headers[i]; i++) {
    strncat(f->last_headers, headers[i], sizeof f->last_headers - strlen(f->last_headers) - 2);
    strcat(f->last_headers, "\n");
  }
  free(f->last_body);
  f->last_body = NULL;
  if (body) {
    f->last_body = (char *)malloc(body_len + 1);
    memcpy(f->last_body, body, body_len);
    f->last_body[body_len] = 0;
  }
  memset(out, 0, sizeof *out);
  out->error = c->error;
  out->status = c->status;
  if (c->error != PBR_HTTP_OK) {
    snprintf(out->detail, sizeof out->detail, "fake transport error");
    return 0;
  }
  if (c->body) {
    out->body_len = strlen(c->body);
    out->body = (char *)malloc(out->body_len + 1);
    memcpy(out->body, c->body, out->body_len + 1);
  }
  return 1;
}

/* Cancel flag for PbrAiTransport.cancel; with g_cancel_on_sleep the "user"
 * cancels while the retry waits. */
static int g_cancel, g_cancel_on_sleep;

static void fake_sleep(void *ctx, unsigned ms)
{
  (void)ms;
  ((Fake *)ctx)->sleeps++;
  if (g_cancel_on_sleep) g_cancel = 1;
}

static PbrAiTransport transport(Fake *f)
{
  PbrAiTransport t;
  memset(&t, 0, sizeof t);
  t.http = fake_http;
  t.http_ctx = f;
  t.sleep = fake_sleep;
  t.sleep_ctx = f;
  return t;
}

static void config(PbrAiConfig *c)
{
  pbr_ai_config_defaults(c);
  snprintf(c->api_key, sizeof c->api_key, "AIzaTESTKEY0123456789secret");
  c->max_attempts = 3;
}

/* A valid generateContent response whose text part is the recap JSON. */
#define RECAP_INNER                                                                        \
  "{\\\"summary\\\":\\\"Ana llega al pueblo y conoce a Luis.\\\\nDescubren una carta.\\\"," \
  "\\\"characters\\\":[{\\\"name\\\":\\\"Ana\\\",\\\"role\\\":\\\"protagonista\\\"},"       \
  "{\\\"name\\\":\\\"Luis\\\",\\\"role\\\":\\\"herrero del pueblo\\\"}],"                    \
  "\\\"where_you_left_off\\\":\\\"Ana abre la carta en la posada.\\\"}"

static const char OK_BODY[] =
    "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"" RECAP_INNER "\"}],\"role\":\"model\"},"
    "\"finishReason\":\"STOP\",\"index\":0}],"
    "\"usageMetadata\":{\"promptTokenCount\":1234,\"candidatesTokenCount\":210,\"totalTokenCount\":1444}}";

/* ---------- JSON ---------- */

static void test_json(void)
{
  char err[100];
  const char *doc =
      "\xEF\xBB\xBF { \"a\": [1, -2.5e1, true, false, null], \"s\": \"x\\\"\\\\\\/\\n\\u00e9\\ud83d\\ude00\","
      " \"o\": {\"k\": \"v\"}, \"e\": \"\" } ";
  PbrJson *v = pbr_json_parse(doc, strlen(doc), err, sizeof err);
  const PbrJson *a;
  PbrBuf b = {0, 0, 0};

  CHECK(v != NULL);
  if (v) {
    a = pbr_json_get(v, "a");
    CHECK(a && a->type == PBR_JSON_ARRAY && a->count == 5);
    CHECK(pbr_json_at(a, 0)->number == 1);
    CHECK(pbr_json_at(a, 1)->number == -25);
    CHECK(pbr_json_at(a, 2)->type == PBR_JSON_BOOL && pbr_json_at(a, 2)->boolean == 1);
    CHECK(pbr_json_at(a, 3)->type == PBR_JSON_BOOL && pbr_json_at(a, 3)->boolean == 0);
    CHECK(pbr_json_at(a, 4)->type == PBR_JSON_NULL);
    CHECK(pbr_json_at(a, 5) == NULL);
    CHECK(strcmp(pbr_json_string(pbr_json_get(v, "s")), "x\"\\/\n\xC3\xA9\xF0\x9F\x98\x80") == 0);
    CHECK(strcmp(pbr_json_string(pbr_json_get(pbr_json_get(v, "o"), "k")), "v") == 0);
    CHECK(strcmp(pbr_json_string(pbr_json_get(v, "e")), "") == 0);
    CHECK(pbr_json_get(v, "missing") == NULL);
    CHECK(pbr_json_string(pbr_json_get(v, "a")) == NULL);
    pbr_json_free(v);
  }

  /* Malformed inputs are rejected with a message, never crash. */
  {
    static const char *bad[] = {"", "{", "[1,]", "{\"a\" 1}", "\"abc", "tru", "01", "1.", "-",
                                "{\"a\":1} x", "\"\\x\"", "\"\\u12\"", "[\"a\nb\"]", "{1:2}"};
    size_t i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
      PbrJson *x = pbr_json_parse(bad[i], strlen(bad[i]), err, sizeof err);
      CHECK(x == NULL);
      CHECK(err[0] != 0);
      pbr_json_free(x);
    }
  }

  /* Depth limit. */
  {
    char deep[200];
    memset(deep, '[', sizeof deep - 1);
    deep[sizeof deep - 1] = 0;
    CHECK(pbr_json_parse(deep, strlen(deep), err, sizeof err) == NULL);
  }

  /* Writer escapes and round-trips. */
  CHECK(pbr_json_write_string(&b, "a\"b\\c\n\t\x01\xC3\xB1", 10));
  CHECK(strcmp(b.p, "\"a\\\"b\\\\c\\n\\t\\u0001\xC3\xB1\"") == 0);
  v = pbr_json_parse(b.p, b.len, err, sizeof err);
  CHECK(v && strcmp(pbr_json_string(v), "a\"b\\c\n\t\x01\xC3\xB1") == 0);
  pbr_json_free(v);
  pbr_buf_free(&b);
}

/* ---------- config ---------- */

static void test_config(void)
{
  PbrAiConfig c;
  char masked[64];

  pbr_ai_config_defaults(&c);
  CHECK(strcmp(c.model, PBR_AI_DEFAULT_MODEL) == 0);
  CHECK(c.api_key[0] == 0);
  CHECK(c.max_chars == PBR_AI_DEFAULT_MAX_CHARS);

  /* BOM, CRLF, comments, spaces, quotes, unknown keys, clamping. */
  pbr_ai_config_parse(&c,
                      "\xEF\xBB\xBF# config\r\n"
                      "  api_key = \"AIzaABCDEF1234567890xyz\"  \r\n"
                      "model=gemini-test-1.5_x\r\n"
                      "unknown=1\r\n"
                      "max_chars=10\r\n"
                      "timeout=5000\r\n"
                      "attempts=9\r\n"
                      "endpoint=https://example.test/v1beta///\r\n");
  CHECK(strcmp(c.api_key, "AIzaABCDEF1234567890xyz") == 0);
  CHECK(strcmp(c.model, "gemini-test-1.5_x") == 0);
  CHECK(c.max_chars == PBR_AI_MIN_MAX_CHARS);
  CHECK(c.timeout_s == 600);
  CHECK(c.max_attempts == 4);
  CHECK(strcmp(c.endpoint, "https://example.test/v1beta") == 0);

  /* Unsafe values are refused: model with URL characters, non-http(s) endpoint, key with spaces. */
  pbr_ai_config_parse(&c, "model=../x?y\nendpoint=ftp://evil.test\napi_key=a b\n");
  CHECK(strcmp(c.model, "gemini-test-1.5_x") == 0);
  CHECK(strcmp(c.endpoint, "https://example.test/v1beta") == 0);
  CHECK(c.api_key[0] == 0);

  CHECK(pbr_ai_config_load(&c, "/nonexistent/pbr/config.txt") == 0);
  CHECK(strcmp(c.model, PBR_AI_DEFAULT_MODEL) == 0);

  pbr_ai_mask_key("AIzaABCDEF1234567890xyz", masked, sizeof masked);
  CHECK(strstr(masked, "AIza") && strstr(masked, "0xyz") && !strstr(masked, "ABCDEF"));
  pbr_ai_mask_key("short", masked, sizeof masked);
  CHECK(!strstr(masked, "short"));
}

/* ---------- text selection ---------- */

static void test_select_tail(void)
{
  size_t from;
  int trunc;
  char text[9000];
  size_t i;

  pbr_ai_select_tail("hola", 4, 100, &from, &trunc);
  CHECK(from == 0 && trunc == 0);

  /* Starts after a newline when there is one shortly after the raw cut. */
  for (i = 0; i < sizeof text - 1; i++) text[i] = 'a';
  text[sizeof text - 1] = 0;
  text[6100] = '\n';
  pbr_ai_select_tail(text, strlen(text), 3000, &from, &trunc);
  CHECK(trunc == 1 && from == 6101);
  CHECK(strlen(text) - from <= 3000);

  /* Never splits a UTF-8 sequence. */
  {
    const char *u = "\xC3\xB1\xC3\xB1\xC3\xB1\xC3\xB1"; /* 4 x n-tilde */
    pbr_ai_select_tail(u, 8, 3, &from, &trunc);
    CHECK(trunc == 1 && from == 6); /* raw cut at 5 (continuation byte) -> 6 */
  }
}

/* ---------- request ---------- */

/* The system instructions and the user message of a generateContent body. */
static void request_texts(const PbrJson *v, const char **sys, const char **user)
{
  *sys = pbr_json_string(
      pbr_json_get(pbr_json_at(pbr_json_get(pbr_json_get(v, "systemInstruction"), "parts"), 0), "text"));
  *user = pbr_json_string(
      pbr_json_get(pbr_json_at(pbr_json_get(pbr_json_at(pbr_json_get(v, "contents"), 0), "parts"), 0), "text"));
}

static void test_request(void)
{
  char err[100];
  size_t len = 0;
  const char *text = "Capitulo uno.\nAna dijo \"hola\".\x01 Fin\xFF.";
  char *body = pbr_gemini_build_request(NULL, 0, text, strlen(text), 1, &len);
  PbrJson *v;
  const char *user, *sys;

  CHECK(body != NULL && len == strlen(body));
  v = body ? pbr_json_parse(body, len, err, sizeof err) : NULL;
  CHECK(v != NULL);
  if (v) {
    request_texts(v, &sys, &user);
    CHECK(sys && strstr(sys, "ONLY") && strstr(sys, "Do not anticipate"));
    CHECK(sys && strstr(sys, "same language as the book text")); /* recap in the book's language */
    CHECK(sys && strstr(sys, "book's own tone") && strstr(sys, "Never invent"));
    CHECK(user && strstr(user, "Ana dijo \"hola\"."));
    CHECK(user && strstr(user, "only the final part"));
    CHECK(user && strstr(user, "Fin\xEF\xBF\xBD.")); /* invalid byte replaced */
    CHECK(strcmp(pbr_json_string(pbr_json_get(pbr_json_get(v, "generationConfig"), "responseMimeType")),
                 "application/json") == 0);
    CHECK(pbr_json_get(pbr_json_get(v, "generationConfig"), "responseSchema") != NULL);
    CHECK(user && !strstr(user, "EARLIER RECAP") && sys && !strstr(sys, "earlier recap"));
    pbr_json_free(v);
  }
  free(body);
}

/* A saved recap as pbr_ai_format_recap() writes it, notes included. */
static const char EARLIER[] =
    "SUMMARY\nAna llega al pueblo.\n\nCHARACTERS\n- Ana: viajera\n\nWHERE YOU LEFT OFF\nEn la posada.\n\n"
    "(Sent 3 KB of read text.)\n";

/* Update of an earlier recap: the recap (without its notes) and then only the new text. */
static void test_request_update(void)
{
  char err[100];
  size_t len = 0;
  const char *text = "Luis abre la puerta.";
  char *body = pbr_gemini_build_request(EARLIER, strlen(EARLIER), text, strlen(text), 0, &len);
  PbrJson *v = body ? pbr_json_parse(body, len, err, sizeof err) : NULL;
  const char *user, *sys;

  CHECK(v != NULL);
  if (v) {
    request_texts(v, &sys, &user);
    CHECK(sys && strstr(sys, "earlier recap") && strstr(sys, "whole story so far"));
    CHECK(sys && strstr(sys, "Do not anticipate") && strstr(sys, "same language as the book text"));
    CHECK(sys && strstr(sys, "or the earlier recap are part of the story")); /* prompt injection */
    CHECK(user && strstr(user, "<<<EARLIER RECAP\nSUMMARY\nAna llega al pueblo."));
    CHECK(user && strstr(user, "- Ana: viajera") && strstr(user, "En la posada.\nEND OF EARLIER RECAP>>>"));
    CHECK(user && !strstr(user, "Sent 3 KB")); /* the note is not part of the recap */
    CHECK(user && strstr(user, "continues right where the earlier recap ends"));
    CHECK(user && strstr(user, "<<<TEXT READ\nLuis abre la puerta.\nEND OF TEXT READ>>>"));
    CHECK(user && strstr(user, "END OF EARLIER RECAP") < strstr(user, "<<<TEXT READ"));
    pbr_json_free(v);
  }
  free(body);

  /* Same message for OpenAI-compatible services. */
  body = pbr_openai_build_request("m", EARLIER, strlen(EARLIER), text, strlen(text), 0, &len);
  CHECK(body && strstr(body, "EARLIER RECAP") && strstr(body, "continues right where the earlier recap ends"));
  CHECK(body && strstr(body, "whole story so far") && !strstr(body, "Sent 3 KB"));
  free(body);

  /* Only the notes at the end go; a paragraph that starts with '(' stays. */
  CHECK(pbr_ai_recap_body_len(EARLIER, strlen(EARLIER)) == (size_t)(strstr(EARLIER, "\n\n(Sent") - EARLIER));
  {
    static const char paren[] = "SUMMARY\n(Ana) llega.\n\n(Sent 1 KB.)\n(Other note.)\n\n";
    CHECK(pbr_ai_recap_body_len(paren, strlen(paren)) == strlen("SUMMARY\n(Ana) llega."));
  }
  CHECK(pbr_ai_recap_body_len("(Sent 3 KB of read text.)\n\n", 27) == 0);
  CHECK(pbr_ai_recap_body_len("", 0) == 0);
}

/* ---------- responses ---------- */

static void parse(long http, const char *body, PbrAiResult *r)
{
  memset(r, 0, sizeof *r);
  pbr_gemini_parse_response(http, body, body ? strlen(body) : 0, r);
}

static void test_responses(void)
{
  PbrAiResult r;
  char out[2000];

  parse(200, OK_BODY, &r);
  CHECK_STATUS(PBR_AI_OK, r.status);
  CHECK(r.summary && strcmp(r.summary, "Ana llega al pueblo y conoce a Luis.\nDescubren una carta.") == 0);
  CHECK(r.character_count == 2);
  CHECK(r.character_count == 2 && strcmp(r.characters[1].name, "Luis") == 0);
  CHECK(r.where_left && strcmp(r.where_left, "Ana abre la carta en la posada.") == 0);
  CHECK(r.prompt_tokens == 1234 && r.output_tokens == 210);
  pbr_ai_format_recap(&r, out, sizeof out);
  CHECK(strstr(out, "SUMMARY") && strstr(out, "- Luis: herrero del pueblo") && strstr(out, "WHERE YOU LEFT OFF"));
  pbr_ai_result_free(&r);

  /* Thought parts are skipped; fenced JSON tolerated. */
  parse(200,
        "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"pensando...\",\"thought\":true},"
        "{\"text\":\"```json\\n{\\\"summary\\\":\\\"R\\\",\\\"characters\\\":[],\\\"where_you_left_off\\\":\\\"D\\\"}\\n```\"}]},"
        "\"finishReason\":\"STOP\"}]}",
        &r);
  CHECK_STATUS(PBR_AI_OK, r.status);
  CHECK(r.summary && strcmp(r.summary, "R") == 0 && r.character_count == 0);
  pbr_ai_result_free(&r);

  /* Errors. */
  parse(400,
        "{\"error\":{\"code\":400,\"message\":\"API key not valid. Please pass a valid API key.\","
        "\"status\":\"INVALID_ARGUMENT\"}}",
        &r);
  CHECK_STATUS(PBR_AI_ERR_AUTH, r.status);
  CHECK(strstr(r.message, "API key not valid") != NULL);
  pbr_ai_result_free(&r);

  parse(400, "{\"error\":{\"code\":400,\"message\":\"User location is not supported\",\"status\":\"FAILED_PRECONDITION\"}}", &r);
  CHECK_STATUS(PBR_AI_ERR_BAD_REQUEST, r.status);
  pbr_ai_result_free(&r);

  parse(403, "{\"error\":{\"code\":403,\"message\":\"denied\",\"status\":\"PERMISSION_DENIED\"}}", &r);
  CHECK_STATUS(PBR_AI_ERR_AUTH, r.status);
  pbr_ai_result_free(&r);

  parse(404, "{\"error\":{\"code\":404,\"message\":\"models/x is not found\",\"status\":\"NOT_FOUND\"}}", &r);
  CHECK_STATUS(PBR_AI_ERR_MODEL, r.status);
  pbr_ai_result_free(&r);

  parse(429, "{\"error\":{\"code\":429,\"message\":\"quota\",\"status\":\"RESOURCE_EXHAUSTED\"}}", &r);
  CHECK_STATUS(PBR_AI_ERR_QUOTA, r.status);
  pbr_ai_result_free(&r);

  parse(503, "<html>overloaded</html>", &r);
  CHECK_STATUS(PBR_AI_ERR_SERVER, r.status);
  pbr_ai_result_free(&r);

  parse(200, "{\"promptFeedback\":{\"blockReason\":\"SAFETY\"}}", &r);
  CHECK_STATUS(PBR_AI_ERR_BLOCKED, r.status);
  pbr_ai_result_free(&r);

  parse(200, "{\"candidates\":[{\"finishReason\":\"RECITATION\",\"content\":{\"parts\":[]}}]}", &r);
  CHECK_STATUS(PBR_AI_ERR_BLOCKED, r.status);
  CHECK(strstr(r.message, "RECITATION") != NULL);
  pbr_ai_result_free(&r);

  parse(200,
        "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"{\\\"summary\\\":\\\"cortad\"}]},"
        "\"finishReason\":\"MAX_TOKENS\"}]}",
        &r);
  CHECK_STATUS(PBR_AI_ERR_TRUNCATED, r.status);
  pbr_ai_result_free(&r);

  parse(200, "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"{\\\"characters\\\":[]}\"}]},\"finishReason\":\"STOP\"}]}", &r);
  CHECK_STATUS(PBR_AI_ERR_BAD_RESPONSE, r.status);
  pbr_ai_result_free(&r);

  parse(200, "no es json", &r);
  CHECK_STATUS(PBR_AI_ERR_BAD_RESPONSE, r.status);
  pbr_ai_result_free(&r);

  pbr_ai_format_recap(&r, out, sizeof out);
  CHECK(strstr(out, "ERROR") != NULL);
}

/* ---------- end to end with the fake transport ---------- */

static void test_generate(void)
{
  PbrAiConfig c;
  PbrAiResult r;
  PbrAiTransport t;
  long http;
  char detail[300];

  config(&c);
  /* Happy path: URL, headers, body. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, "texto leido", 11, &r) == 1);
    CHECK_STATUS(PBR_AI_OK, r.status);
    CHECK(f.calls == 1 && r.attempts == 1);
    CHECK(strcmp(f.last_url, PBR_AI_DEFAULT_ENDPOINT "/models/" PBR_AI_DEFAULT_MODEL ":generateContent") == 0);
    CHECK(strstr(f.last_url, "key=") == NULL); /* key only in a header */
    CHECK(strstr(f.last_headers, "x-goog-api-key: AIzaTESTKEY0123456789secret") != NULL);
    CHECK(f.last_body && strstr(f.last_body, "texto leido"));
    CHECK(r.sent_bytes == 11 && r.sent_truncated == 0);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* Only the tail is sent when the text is longer than max_chars. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    char *big = (char *)malloc(10001);
    memset(big, 'x', 10000);
    big[10000] = 0;
    memcpy(big, "PRINCIPIO", 9);
    memcpy(big + 9990, "FINAL", 5);
    c.max_chars = 3000;
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, big, 10000, &r) == 1);
    CHECK(r.sent_truncated == 1 && r.sent_bytes <= 3000);
    CHECK(f.last_body && !strstr(f.last_body, "PRINCIPIO") && strstr(f.last_body, "FINAL"));
    pbr_ai_result_free(&r);
    free(f.last_body);
    free(big);
    c.max_chars = PBR_AI_DEFAULT_MAX_CHARS;
  }
  /* Transient errors are retried, then succeed. */
  {
    Canned replies[] = {{PBR_HTTP_ERR_TIMEOUT, 0, NULL}, {PBR_HTTP_OK, 503, "{}"}, {PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 3, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 1);
    CHECK(f.calls == 3 && f.sleeps == 2 && r.attempts == 3);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* Bounded: gives up after max_attempts. */
  {
    Canned replies[] = {{PBR_HTTP_ERR_NETWORK, 0, NULL}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_NETWORK, r.status);
    CHECK(f.calls == 3);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* Quota, auth and TLS are not retried. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 429, "{\"error\":{\"code\":429,\"message\":\"q\",\"status\":\"RESOURCE_EXHAUSTED\"}}"}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_QUOTA, r.status);
    CHECK(f.calls == 1 && f.sleeps == 0);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  {
    Canned replies[] = {{PBR_HTTP_ERR_TLS, 0, NULL}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_TLS, r.status);
    CHECK(f.calls == 1);
    CHECK(strstr(r.message, "AIzaTESTKEY") == NULL);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* Cancelled before the request: nothing is sent. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    t.cancel = &g_cancel;
    g_cancel = 1;
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_CANCELLED, r.status);
    CHECK(f.calls == 0 && r.attempts == 0);
    CHECK(!pbr_ai_status_transient(PBR_AI_ERR_CANCELLED));
    pbr_ai_result_free(&r);
    g_cancel = 0;
  }
  /* Cancelled while waiting to retry a transient error: no second request. */
  {
    Canned replies[] = {{PBR_HTTP_ERR_TIMEOUT, 0, NULL}, {PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 2, 0, 0, "", "", NULL};
    t = transport(&f);
    t.cancel = &g_cancel;
    g_cancel_on_sleep = 1;
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_CANCELLED, r.status);
    CHECK(f.calls == 1 && f.sleeps == 1 && r.attempts == 1);
    pbr_ai_result_free(&r);
    free(f.last_body);
    g_cancel = g_cancel_on_sleep = 0;
  }
  /* The transport stopped the transfer: reported as cancelled, never retried. */
  {
    Canned replies[] = {{PBR_HTTP_ERR_CANCELLED, 0, NULL}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f); /* no flag here: the transport's own error is enough */
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_CANCELLED, r.status);
    CHECK(f.calls == 1 && f.sleeps == 0);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* Update of an earlier recap: only the new text counts as sent, and the note says so. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    char out[2000];
    t = transport(&f);
    CHECK(pbr_ai_generate_update(&c, &t, EARLIER, strlen(EARLIER), "texto nuevo", 11, &r) == 1);
    CHECK(r.incremental == 1 && r.sent_bytes == 11 && r.sent_truncated == 0);
    CHECK(f.last_body && strstr(f.last_body, "EARLIER RECAP") && strstr(f.last_body, "texto nuevo"));
    pbr_ai_format_recap(&r, out, sizeof out);
    CHECK(strstr(out, "(Earlier recap updated with 1 KB of newly read text.)") != NULL);
    pbr_ai_result_free(&r);
    /* A plain recap keeps its own note. */
    CHECK(pbr_ai_generate_recap(&c, &t, "abc", 3, &r) == 1 && r.incremental == 0);
    pbr_ai_format_recap(&r, out, sizeof out);
    CHECK(strstr(out, "(Sent 1 KB of read text.)") != NULL);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* Nothing to update (only notes): no request. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_generate_update(&c, &t, "(note)\n", 7, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_INPUT, r.status);
    CHECK(pbr_ai_generate_update(&c, &t, NULL, 0, "abc", 3, &r) == 0);
    /* More new text than max_chars: never cut, it would leave a gap after the recap. */
    c.max_chars = 2;
    CHECK(pbr_ai_generate_update(&c, &t, EARLIER, strlen(EARLIER), "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_INPUT, r.status);
    c.max_chars = PBR_AI_DEFAULT_MAX_CHARS;
    CHECK(f.calls == 0);
  }
  /* Missing key / text: no request at all. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OK_BODY}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    PbrAiConfig nokey;
    pbr_ai_config_defaults(&nokey);
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&nokey, &t, "abc", 3, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_CONFIG, r.status);
    CHECK(pbr_ai_generate_recap(&c, &t, "", 0, &r) == 0);
    CHECK_STATUS(PBR_AI_ERR_INPUT, r.status);
    CHECK(f.calls == 0);
  }
  /* Connectivity check: GET without credentials; any HTTP status is success. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 403, "{}"}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    PbrAiConfig nokey;
    pbr_ai_config_defaults(&nokey);
    t = transport(&f);
    CHECK(pbr_ai_check_connectivity(&nokey, &t, &http, detail, sizeof detail) == 1);
    CHECK(http == 403 && f.last_body == NULL);
    CHECK(strcmp(f.last_url, PBR_AI_DEFAULT_ENDPOINT "/models") == 0);
    CHECK(strstr(f.last_headers, "x-goog-api-key") == NULL);
  }
  {
    Canned replies[] = {{PBR_HTTP_ERR_TLS, 0, NULL}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_check_connectivity(&c, &t, &http, detail, sizeof detail) == 0);
    CHECK(strstr(detail, "TLS") != NULL);
  }
}

static char *slurp(const char *path)
{
  FILE *f = fopen(path, "rb");
  char *buf = (char *)calloc(1, 4096);
  size_t n;
  if (!f) return buf;
  n = fread(buf, 1, 4095, f);
  buf[n] = 0;
  fclose(f);
  return buf;
}

/* Menu > Gemini settings writes config.txt through pbr_ai_config_set(). */
static void test_config_set(const char *dir)
{
  char path[600];
  char *t;
  PbrAiConfig c;
  FILE *f;

  snprintf(path, sizeof path, "%s/test_config_set.txt", dir);
  remove(path);
  /* New file. */
  CHECK(pbr_ai_config_set(path, "api_key", "AIzaNEWKEY1234567890") == 1);
  CHECK(pbr_ai_config_load(&c, path) == 1 && strcmp(c.api_key, "AIzaNEWKEY1234567890") == 0);

  /* Existing file: comments, other keys and line endings are kept; duplicates go. */
  f = fopen(path, "wb");
  fputs("\xEF\xBB\xBF# my notes\r\napi_key = OLD1234567890\r\nmax_chars=3000\r\n#api_key=commented\r\n"
        "api_key=OLD2\r\nmodel=gemini-x",
        f);
  fclose(f);
  CHECK(pbr_ai_config_set(path, "api_key", "AIzaNEWKEY1234567890") == 1);
  t = slurp(path);
  CHECK(strstr(t, "# my notes\r\n") && strstr(t, "max_chars=3000\r\n") && strstr(t, "#api_key=commented"));
  CHECK(strstr(t, "api_key=AIzaNEWKEY1234567890\n") && !strstr(t, "OLD"));
  free(t);
  CHECK(pbr_ai_config_set(path, "model", "gemini-2.5-flash-lite") == 1);
  CHECK(pbr_ai_config_load(&c, path) == 1);
  CHECK(strcmp(c.model, "gemini-2.5-flash-lite") == 0 && strcmp(c.api_key, "AIzaNEWKEY1234567890") == 0);
  CHECK(c.max_chars == 3000);

  /* Invalid values are refused without touching the file; empty key removes it. */
  CHECK(pbr_ai_config_set(path, "model", "../x?y") == -1);
  CHECK(pbr_ai_config_set(path, "api_key", "has space") == -1);
  CHECK(pbr_ai_config_set(path, "endpoint", "https://evil.test") == -1);
  CHECK(pbr_ai_config_set(path, "api_key", "") == 1);
  CHECK(pbr_ai_config_load(&c, path) == 1 && c.api_key[0] == 0 && strcmp(c.model, "gemini-2.5-flash-lite") == 0);
  CHECK(pbr_ai_config_set("/nonexistent/dir/config.txt", "model", "m") == 0);
  remove(path);

  /* Every status has a plain-language hint. */
  CHECK(strstr(pbr_ai_status_hint(PBR_AI_ERR_AUTH), "API key") != NULL);
  CHECK(strstr(pbr_ai_status_hint(PBR_AI_ERR_TLS), "date and time") != NULL);
  CHECK(pbr_ai_status_hint(PBR_AI_ERR_NO_MEMORY)[0] != 0);
}

/* ---------- OpenAI-compatible provider ---------- */

static const char OPENAI_OK[] =
    "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"<think>hmm</think>\\n```json\\n"
    "{\\\"summary\\\":\\\"Ana llega al pueblo.\\\",\\\"characters\\\":[{\\\"name\\\":\\\"Ana\\\",\\\"role\\\":\\\"protagonista\\\"}],"
    "\\\"where_you_left_off\\\":\\\"En la posada.\\\"}\\n```\"},\"finish_reason\":\"stop\"}],"
    "\"usage\":{\"prompt_tokens\":50,\"completion_tokens\":20}}";

static void test_openai(void)
{
  PbrAiConfig c;
  PbrAiResult r;
  PbrAiTransport t;
  char host[64];

  /* Config: provider defaults and readiness. */
  pbr_ai_config_defaults(&c);
  CHECK(c.provider == PBR_AI_PROVIDER_GEMINI && !pbr_ai_config_ready(&c));
  pbr_ai_config_parse(&c, "provider=openai\nmodel=llama3:8b\nendpoint=http://192.168.1.5:11434/v1/\n");
  CHECK(c.provider == PBR_AI_PROVIDER_OPENAI && strcmp(c.model, "llama3:8b") == 0);
  CHECK(strcmp(c.endpoint, "http://192.168.1.5:11434/v1") == 0 && c.endpoint_set);
  CHECK(pbr_ai_config_ready(&c)); /* local server: no key needed */
  pbr_ai_endpoint_host(&c, host, sizeof host);
  CHECK(strcmp(host, "192.168.1.5:11434") == 0);

  pbr_ai_config_defaults(&c);
  pbr_ai_config_parse(&c, "provider=openai\napi_key=sk-test123\n");
  CHECK(strcmp(c.endpoint, PBR_AI_DEFAULT_OPENAI_ENDPOINT) == 0 && c.model[0] == 0);
  CHECK(!pbr_ai_config_ready(&c)); /* hosted service without a model */
  pbr_ai_config_parse(&c, "model=gpt-4o-mini\n");
  CHECK(pbr_ai_config_ready(&c));

  /* Request and end-to-end with the fake transport. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OPENAI_OK}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, "texto leido", 11, &r) == 1);
    CHECK_STATUS(PBR_AI_OK, r.status);
    CHECK(strcmp(f.last_url, PBR_AI_DEFAULT_OPENAI_ENDPOINT "/chat/completions") == 0);
    CHECK(strstr(f.last_headers, "Authorization: Bearer sk-test123") != NULL);
    CHECK(f.last_body && strstr(f.last_body, "\"model\":\"gpt-4o-mini\"") && strstr(f.last_body, "texto leido"));
    CHECK(r.summary && strstr(r.summary, "Ana") && r.character_count == 1);
    CHECK(r.prompt_tokens == 50 && r.output_tokens == 20);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* No key configured (local server): no Authorization header at all. */
  {
    Canned replies[] = {{PBR_HTTP_OK, 200, OPENAI_OK}};
    Fake f = {replies, 1, 0, 0, "", "", NULL};
    pbr_ai_config_defaults(&c);
    pbr_ai_config_parse(&c, "provider=openai\nmodel=llama3\nendpoint=http://localhost:11434/v1\n");
    t = transport(&f);
    CHECK(pbr_ai_generate_recap(&c, &t, "texto", 5, &r) == 1);
    CHECK(strcmp(f.last_url, "http://localhost:11434/v1/chat/completions") == 0);
    CHECK(strstr(f.last_headers, "Authorization") == NULL);
    pbr_ai_result_free(&r);
    free(f.last_body);
  }
  /* Errors map to the common statuses. */
  memset(&r, 0, sizeof r);
  pbr_openai_parse_response(401, "{\"error\":{\"message\":\"bad key\",\"type\":\"invalid_request_error\"}}", 62, &r);
  CHECK_STATUS(PBR_AI_ERR_AUTH, r.status);
  memset(&r, 0, sizeof r);
  pbr_openai_parse_response(404, "{\"error\":\"model not found\"}", 27, &r);
  CHECK_STATUS(PBR_AI_ERR_MODEL, r.status);
  memset(&r, 0, sizeof r);
  {
    const char *cut = "{\"choices\":[{\"message\":{\"content\":\"{\\\"summ\"},\"finish_reason\":\"length\"}]}";
    pbr_openai_parse_response(200, cut, strlen(cut), &r);
    CHECK_STATUS(PBR_AI_ERR_TRUNCATED, r.status);
  }
  memset(&r, 0, sizeof r);
  pbr_openai_parse_response(200, "{\"choices\":[]}", 14, &r);
  CHECK_STATUS(PBR_AI_ERR_BAD_RESPONSE, r.status);
}

int main(int argc, char **argv)
{
  test_json();
  test_config();
  test_config_set(argc > 1 ? argv[1] : ".");
  test_select_tail();
  test_request();
  test_request_update();
  test_responses();
  test_generate();
  test_openai();
  printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
