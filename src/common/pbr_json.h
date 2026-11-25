#ifndef PBR_JSON_H
#define PBR_JSON_H

#include <stddef.h>

#include "common/pbr_buf.h"

/* Minimal JSON reader/writer (RFC 8259), no external dependency, host-testable.
 * Used for the Gemini API and for the firmware launcher config (view.json).
 * The parser builds a small tree; strings are unescaped to UTF-8 (\uXXXX and
 * surrogate pairs). Object key order and the exact text of numbers are kept, so
 * pbr_json_write() reproduces every value of a parsed document faithfully.
 * Limits: nesting depth PBR_JSON_MAX_DEPTH. */

#define PBR_JSON_MAX_DEPTH 64

typedef enum {
  PBR_JSON_NULL = 0,
  PBR_JSON_BOOL,
  PBR_JSON_NUMBER,
  PBR_JSON_STRING,
  PBR_JSON_ARRAY,
  PBR_JSON_OBJECT
} PbrJsonType;

typedef struct PbrJson PbrJson;
struct PbrJson {
  PbrJsonType type;
  int boolean;
  double number;
  char *raw;       /* NUMBER: the number exactly as written in the input */
  char *str;       /* STRING: NUL-terminated UTF-8 (may contain embedded NULs) */
  size_t str_len;
  size_t count;    /* ARRAY / OBJECT: number of items */
  char **keys;     /* OBJECT only */
  PbrJson **items;
};

/* Returns NULL on error; then err (if given) describes where. */
PbrJson *pbr_json_parse(const char *text, size_t len, char *err, size_t err_n);
void pbr_json_free(PbrJson *v);

/* Lookups return NULL when missing or of the wrong container type. */
const PbrJson *pbr_json_get(const PbrJson *obj, const char *key);
PbrJson *pbr_json_get_mut(PbrJson *obj, const char *key);
const PbrJson *pbr_json_at(const PbrJson *arr, size_t i);
/* String value, or NULL when v is not a string. */
const char *pbr_json_string(const PbrJson *v);

/* ---------- building / editing (NULL or 0 on OOM) ---------- */

PbrJson *pbr_json_new_object(void);
PbrJson *pbr_json_new_string(const char *s);
/* Sets obj[key] = val, replacing (and freeing) a previous value with that key
 * in place, or appending a new key at the end. Takes ownership of val, also on
 * failure. Returns 0 if obj is not an object or on OOM. */
int pbr_json_object_set(PbrJson *obj, const char *key, PbrJson *val);
/* Appends val to an array. Takes ownership of val, also on failure. */
int pbr_json_array_append(PbrJson *arr, PbrJson *val);

/* ---------- writing ---------- */

/* Appends s (n bytes) as a quoted, escaped JSON string. Returns 0 on OOM. */
int pbr_json_write_string(PbrBuf *b, const char *s, size_t n);
/* Appends v as indented JSON (2 spaces) followed by a newline. 0 on OOM. */
int pbr_json_write(PbrBuf *b, const PbrJson *v);

#endif
