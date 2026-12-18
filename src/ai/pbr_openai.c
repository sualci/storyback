/* OpenAI-compatible chat completions: request body and response parsing. */
#include "ai/pbr_openai.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai/pbr_gemini.h"
#include "common/pbr_buf.h"
#include "common/pbr_json.h"

/* There is no response schema here, so the shape is spelled out. */
static const char JSON_SHAPE[] =
    "\n\nAnswer with ONLY one JSON object, no other text and no code fences, exactly like this:\n"
    "{\"summary\": \"...\", \"characters\": [{\"name\": \"...\", \"role\": \"...\"}], "
    "\"where_you_left_off\": \"...\"}";

#define PUT(lit) pbr_buf_append(&b, lit, sizeof(lit) - 1)

char *pbr_openai_build_request(const char *model, const char *earlier, size_t earlier_len, const char *text,
                               size_t len, int truncated, size_t *out_len)
{
  PbrBuf b = {0, 0, 0}, user = {0, 0, 0}, system = {0, 0, 0};
  const char *prompt = pbr_ai_system_prompt(earlier != NULL);
  int ok = pbr_ai_build_user_text(&user, earlier, earlier_len, text, len, truncated) &&
           pbr_buf_append(&system, prompt, strlen(prompt)) &&
           pbr_buf_append(&system, JSON_SHAPE, sizeof JSON_SHAPE - 1);

  ok = ok && PUT("{\"model\":") && pbr_json_write_string(&b, model, strlen(model)) &&
       PUT(",\"messages\":[{\"role\":\"system\",\"content\":") &&
       pbr_json_write_string(&b, system.p, system.len) &&
       PUT("},{\"role\":\"user\",\"content\":") && pbr_json_write_string(&b, user.p, user.len) &&
       PUT("}],\"temperature\":0.6,\"max_tokens\":8192,\"stream\":false,"
           "\"response_format\":{\"type\":\"json_object\"}}");
  pbr_buf_free(&user);
  pbr_buf_free(&system);
  if (!ok) {
    pbr_buf_free(&b);
    return NULL;
  }
  if (out_len) *out_len = b.len;
  return b.p;
}

static void api_error(long http, const PbrJson *root, PbrAiResult *r)
{
  const PbrJson *err = pbr_json_get(root, "error");
  /* OpenAI: {"error":{"message","type","code"}}; some servers send a plain string. */
  const char *msg = pbr_json_string(pbr_json_get(err, "message"));
  const char *type = pbr_json_string(pbr_json_get(err, "type"));
  PbrAiStatus st;

  if (!msg) msg = pbr_json_string(err);
  if (http == 401 || http == 403) st = PBR_AI_ERR_AUTH;
  else if (http == 404) st = PBR_AI_ERR_MODEL;
  else if (http == 429) st = PBR_AI_ERR_QUOTA;
  else if (http == 408) st = PBR_AI_ERR_TIMEOUT;
  else if (http >= 500) st = PBR_AI_ERR_SERVER;
  else st = PBR_AI_ERR_BAD_REQUEST;
  r->status = st;
  snprintf(r->message, sizeof r->message, "%s%s%s", type ? type : "", type ? ": " : "",
           msg ? msg : "no details");
}

static long usage_value(const PbrJson *usage, const char *key)
{
  const PbrJson *v = pbr_json_get(usage, key);
  return v && v->type == PBR_JSON_NUMBER ? (long)v->number : 0;
}

void pbr_openai_parse_response(long http, const char *body, size_t len, PbrAiResult *r)
{
  char err[120];
  PbrJson *root;
  const PbrJson *choice, *usage, *content;
  const char *finish, *s, *e;
  size_t n;

  r->http_status = http;
  root = body && len ? pbr_json_parse(body, len, err, sizeof err) : NULL;
  if (http != 200) {
    api_error(http, root, r); /* root may be NULL: lookups on NULL return NULL */
    pbr_json_free(root);
    return;
  }
  if (!root) {
    r->status = PBR_AI_ERR_BAD_RESPONSE;
    snprintf(r->message, sizeof r->message, "HTTP 200 response without valid JSON");
    return;
  }
  usage = pbr_json_get(root, "usage");
  r->prompt_tokens = usage_value(usage, "prompt_tokens");
  r->output_tokens = usage_value(usage, "completion_tokens");

  choice = pbr_json_at(pbr_json_get(root, "choices"), 0);
  if (!choice) {
    r->status = PBR_AI_ERR_BAD_RESPONSE;
    snprintf(r->message, sizeof r->message, "response without choices");
    pbr_json_free(root);
    return;
  }
  finish = pbr_json_string(pbr_json_get(choice, "finish_reason"));
  content = pbr_json_get(pbr_json_get(choice, "message"), "content");
  if (finish && strcmp(finish, "content_filter") == 0) {
    r->status = PBR_AI_ERR_BLOCKED;
    snprintf(r->message, sizeof r->message, "finish_reason: content_filter");
  } else if (!content || content->type != PBR_JSON_STRING || !content->str_len) {
    r->status = finish && strcmp(finish, "length") == 0 ? PBR_AI_ERR_TRUNCATED : PBR_AI_ERR_BAD_RESPONSE;
    snprintf(r->message, sizeof r->message, "response without text");
  } else {
    /* Keep the outermost {...}: some models add prose or a <think> block. */
    s = content->str;
    e = content->str + content->str_len;
    while (s < e && *s != '{') s++;
    while (e > s && e[-1] != '}') e--;
    n = (size_t)(e - s);
    pbr_ai_parse_recap_json(s, n, r);
    if (r->status == PBR_AI_ERR_BAD_RESPONSE && finish && strcmp(finish, "length") == 0) {
      r->status = PBR_AI_ERR_TRUNCATED;
      snprintf(r->message, sizeof r->message, "the answer was cut by the token limit");
    }
  }
  pbr_json_free(root);
}