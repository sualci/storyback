#ifndef PBR_OPENAI_H
#define PBR_OPENAI_H

#include <stddef.h>

#include "ai/pbr_ai.h"

/* OpenAI-compatible chat completions (OpenAI, OpenRouter, Ollama, LM Studio,
 * llama.cpp server...), used by pbr_ai_generate_recap() and
 * pbr_ai_generate_update() when config.txt says
 * provider=openai.
 * API: POST {endpoint}/chat/completions, "Authorization: Bearer <key>" when a
 * key is configured. The recap uses the same instructions as Gemini. */

/* Request body (malloc'd JSON); `earlier` as in pbr_gemini_build_request().
 * Returns NULL on OOM. */
char *pbr_openai_build_request(const char *model, const char *earlier, size_t earlier_len, const char *text,
                               size_t len, int truncated, size_t *out_len);

/* Parses a chat completions HTTP response into r (status, message, recap). */
void pbr_openai_parse_response(long http_status, const char *body, size_t len, PbrAiResult *r);

#endif