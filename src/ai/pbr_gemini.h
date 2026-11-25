#ifndef PBR_GEMINI_H
#define PBR_GEMINI_H

#include <stddef.h>

#include "ai/pbr_ai.h"
#include "common/pbr_buf.h"

/* Gemini generateContent specifics, used by pbr_ai_generate_recap() (and by
 * the host tests). The rest of the app only sees pbr_ai.h.
 * API: POST {endpoint}/models/{model}:generateContent, key in x-goog-api-key. */

/* Request body for generateContent (malloc'd JSON). Invalid UTF-8 in the
 * text is replaced by U+FFFD. Returns NULL on OOM. */
char *pbr_gemini_build_request(const char *text, size_t len, int truncated, size_t *out_len);

/* Parses a generateContent HTTP response into r (status, message, recap). */
void pbr_gemini_parse_response(long http_status, const char *body, size_t len, PbrAiResult *r);

/* Shared with the other provider (pbr_openai.c): the instructions, the user
 * message that wraps the read text (invalid UTF-8 replaced by U+FFFD; 0 on
 * OOM) and the parser of the recap JSON the model writes. */
extern const char PBR_AI_SYSTEM_PROMPT[];
int pbr_ai_build_user_text(PbrBuf *user, const char *text, size_t len, int truncated);
void pbr_ai_parse_recap_json(const char *text, size_t len, PbrAiResult *r);

#endif
