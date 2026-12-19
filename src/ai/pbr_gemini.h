#ifndef PBR_GEMINI_H
#define PBR_GEMINI_H

#include <stddef.h>

#include "ai/pbr_ai.h"
#include "common/pbr_buf.h"
#include "common/pbr_json.h"

/* Gemini generateContent specifics, used by pbr_ai_generate_recap() (and by
 * the host tests). The rest of the app only sees pbr_ai.h.
 * API: POST {endpoint}/models/{model}:generateContent, key in x-goog-api-key. */

/* Request body for generateContent (malloc'd JSON). With `earlier` (a saved
 * recap, see pbr_ai_generate_update()) it asks to update that recap with
 * `text`, the text read since; with NULL, for a recap of `text` alone.
 * Invalid UTF-8 is replaced by U+FFFD. Returns NULL on OOM. */
char *pbr_gemini_build_request(const char *earlier, size_t earlier_len, const char *text, size_t len,
                               int truncated, size_t *out_len);

/* Parses a generateContent HTTP response into r (status, message, recap). */
void pbr_gemini_parse_response(long http_status, const char *body, size_t len, PbrAiResult *r);

/* Shared with the other provider (pbr_openai.c): the instructions (for a new
 * recap, or for the update of an earlier one), the user message that wraps
 * the earlier recap, if any, and the read text (invalid UTF-8 replaced by
 * U+FFFD; 0 on OOM) and the parser of the recap JSON the model writes. */
const char *pbr_ai_system_prompt(int update);
int pbr_ai_build_user_text(PbrBuf *user, const char *earlier, size_t earlier_len, const char *text,
                           size_t len, int truncated);
void pbr_ai_parse_recap_json(const char *text, size_t len, PbrAiResult *r);
/* Status for an HTTP error answer; both APIs use the same codes (401/403 key,
 * 404 model, 429 quota, 408 timeout, 5xx server, other 4xx request). */
PbrAiStatus pbr_ai_http_error_status(long http);
/* Number `key` of a JSON object as a long (token counts); 0 when missing. */
long pbr_ai_json_long(const PbrJson *obj, const char *key);

#endif
