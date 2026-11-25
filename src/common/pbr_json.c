#include "common/pbr_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *p, *end, *start;
  char *err;
  size_t err_n;
} Parser;

static void fail(Parser *ps, const char *what)
{
  if (ps->err && ps->err_n && !ps->err[0])
    snprintf(ps->err, ps->err_n, "JSON: %s (byte %lu)", what, (unsigned long)(ps->p - ps->start));
}

static void skip_ws(Parser *ps)
{
  while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r'))
    ps->p++;
}

static PbrJson *new_value(PbrJsonType t)
{
  PbrJson *v = (PbrJson *)calloc(1, sizeof *v);
  if (v) v->type = t;
  return v;
}

void pbr_json_free(PbrJson *v)
{
  size_t i;
  if (!v) return;
  for (i = 0; i < v->count; i++) {
    if (v->keys) free(v->keys[i]);
    if (v->items) pbr_json_free(v->items[i]);
  }
  free(v->keys);
  free(v->items);
  free(v->str);
  free(v->raw);
  free(v);
}

static int hex4(const char *s, unsigned *out)
{
  unsigned v = 0;
  int i;
  for (i = 0; i < 4; i++) {
    char c = s[i];
    v <<= 4;
    if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
    else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
    else return 0;
  }
  *out = v;
  return 1;
}

static int put_utf8(PbrBuf *b, unsigned cp)
{
  char u[4];
  size_t n;
  if (cp < 0x80) { u[0] = (char)cp; n = 1; }
  else if (cp < 0x800) { u[0] = (char)(0xC0 | (cp >> 6)); u[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
  else if (cp < 0x10000) {
    u[0] = (char)(0xE0 | (cp >> 12)); u[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    u[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
  } else {
    u[0] = (char)(0xF0 | (cp >> 18)); u[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    u[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); u[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
  }
  return pbr_buf_append(b, u, n);
}

/* Value of a one-character escape (\" \\ \/ \b \f \n \r \t). */
static char simple_escape(char c)
{
  switch (c) {
    case 'b': return '\b';
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    default: return c; /* '"', '\\', '/' */
  }
}

/* Parses a string starting at the opening quote. On success the buffer owns
 * the unescaped bytes (caller takes b->p). */
static int parse_string_raw(Parser *ps, PbrBuf *b)
{
  ps->p++; /* opening quote */
  if (!pbr_buf_reserve(b, 0)) { fail(ps, "out of memory"); return 0; }
  b->p[0] = 0;
  while (ps->p < ps->end) {
    unsigned char c = (unsigned char)*ps->p;
    if (c == '"') { ps->p++; return 1; }
    if (c < 0x20) { fail(ps, "control character in string"); return 0; }
    if (c != '\\') {
      const char *run = ps->p;
      while (ps->p < ps->end && *ps->p != '"' && *ps->p != '\\' && (unsigned char)*ps->p >= 0x20) ps->p++;
      if (!pbr_buf_append(b, run, (size_t)(ps->p - run))) { fail(ps, "out of memory"); return 0; }
      continue;
    }
    if (ps->end - ps->p < 2) break;
    ps->p++;
    switch (*ps->p) {
      case '"': case '\\': case '/':
      case 'b': case 'f': case 'n': case 'r': case 't': {
        char out = simple_escape(*ps->p);
        if (!pbr_buf_putc(b, out)) { fail(ps, "out of memory"); return 0; }
        ps->p++;
        break;
      }
      case 'u': {
        unsigned cp, lo;
        if (ps->end - ps->p < 5 || !hex4(ps->p + 1, &cp)) { fail(ps, "invalid \\u escape"); return 0; }
        ps->p += 5;
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          if (ps->end - ps->p >= 6 && ps->p[0] == '\\' && ps->p[1] == 'u' && hex4(ps->p + 2, &lo) &&
              lo >= 0xDC00 && lo <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            ps->p += 6;
          } else {
            cp = 0xFFFD; /* lone high surrogate */
          }
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
          cp = 0xFFFD; /* lone low surrogate */
        }
        if (!put_utf8(b, cp)) { fail(ps, "out of memory"); return 0; }
        break;
      }
      default:
        fail(ps, "invalid escape");
        return 0;
    }
  }
  fail(ps, "unterminated string");
  return 0;
}

static PbrJson *parse_value(Parser *ps, int depth);

static int push_item(PbrJson *c, char *key, PbrJson *item, size_t *cap)
{
  if (c->count == *cap) {
    size_t ncap = *cap ? *cap * 2 : 8;
    PbrJson **ni = (PbrJson **)realloc(c->items, ncap * sizeof *ni);
    if (!ni) return 0;
    c->items = ni;
    if (c->type == PBR_JSON_OBJECT) {
      char **nk = (char **)realloc(c->keys, ncap * sizeof *nk);
      if (!nk) return 0;
      c->keys = nk;
    }
    *cap = ncap;
  }
  if (c->type == PBR_JSON_OBJECT) c->keys[c->count] = key;
  c->items[c->count++] = item;
  return 1;
}

static PbrJson *parse_container(Parser *ps, int depth, int is_object)
{
  PbrJson *c = new_value(is_object ? PBR_JSON_OBJECT : PBR_JSON_ARRAY);
  size_t cap = 0;
  char close = is_object ? '}' : ']';
  if (!c) { fail(ps, "out of memory"); return NULL; }
  ps->p++;
  skip_ws(ps);
  if (ps->p < ps->end && *ps->p == close) { ps->p++; return c; }
  for (;;) {
    char *key = NULL;
    PbrJson *item;
    skip_ws(ps);
    if (is_object) {
      PbrBuf kb = {0, 0, 0};
      if (ps->p >= ps->end || *ps->p != '"') { fail(ps, "key expected"); goto bad; }
      if (!parse_string_raw(ps, &kb)) { pbr_buf_free(&kb); goto bad; }
      key = kb.p;
      skip_ws(ps);
      if (ps->p >= ps->end || *ps->p != ':') { free(key); fail(ps, "':' expected"); goto bad; }
      ps->p++;
    }
    item = parse_value(ps, depth + 1);
    if (!item) { free(key); goto bad; }
    if (!push_item(c, key, item, &cap)) {
      free(key);
      pbr_json_free(item);
      fail(ps, "out of memory");
      goto bad;
    }
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
    if (ps->p < ps->end && *ps->p == close) { ps->p++; return c; }
    fail(ps, is_object ? "',' or '}' expected" : "',' or ']' expected");
    goto bad;
  }
bad:
  pbr_json_free(c);
  return NULL;
}

static PbrJson *parse_number(Parser *ps)
{
  const char *s = ps->p;
  int is_int = 1;
  double v = 0;
  PbrJson *n;
  if (ps->p < ps->end && *ps->p == '-') ps->p++;
  if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') { fail(ps, "invalid number"); return NULL; }
  if (*ps->p == '0') ps->p++;
  else while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') ps->p++;
  if (ps->p < ps->end && *ps->p == '.') {
    is_int = 0;
    ps->p++;
    if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') { fail(ps, "invalid number"); return NULL; }
    while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') ps->p++;
  }
  if (ps->p < ps->end && (*ps->p == 'e' || *ps->p == 'E')) {
    is_int = 0;
    ps->p++;
    if (ps->p < ps->end && (*ps->p == '+' || *ps->p == '-')) ps->p++;
    if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') { fail(ps, "invalid number"); return NULL; }
    while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') ps->p++;
  }
  if (is_int) {
    /* Locale-independent for the integers we actually use (codes, counts). */
    const char *q = s + (*s == '-');
    while (q < ps->p) v = v * 10 + (*q++ - '0');
    if (*s == '-') v = -v;
  } else {
    char tmp[64];
    size_t len = (size_t)(ps->p - s);
    if (len >= sizeof tmp) len = sizeof tmp - 1;
    memcpy(tmp, s, len);
    tmp[len] = 0;
    v = strtod(tmp, NULL);
  }
  n = new_value(PBR_JSON_NUMBER);
  if (n) n->raw = pbr_strndup(s, (size_t)(ps->p - s)); /* written back verbatim */
  if (!n || !n->raw) {
    pbr_json_free(n);
    fail(ps, "out of memory");
    return NULL;
  }
  n->number = v;
  return n;
}

static int match_word(Parser *ps, const char *w)
{
  size_t n = strlen(w);
  if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, w, n) != 0) return 0;
  ps->p += n;
  return 1;
}

static PbrJson *parse_value(Parser *ps, int depth)
{
  PbrJson *v;
  if (depth > PBR_JSON_MAX_DEPTH) { fail(ps, "nesting too deep"); return NULL; }
  skip_ws(ps);
  if (ps->p >= ps->end) { fail(ps, "unexpected end"); return NULL; }
  switch (*ps->p) {
    case '{': return parse_container(ps, depth, 1);
    case '[': return parse_container(ps, depth, 0);
    case '"': {
      PbrBuf b = {0, 0, 0};
      if (!parse_string_raw(ps, &b)) { pbr_buf_free(&b); return NULL; }
      v = new_value(PBR_JSON_STRING);
      if (!v) { pbr_buf_free(&b); fail(ps, "out of memory"); return NULL; }
      v->str = b.p;
      v->str_len = b.len;
      return v;
    }
    case 't':
    case 'f': {
      int is_true = match_word(ps, "true");
      if (is_true || match_word(ps, "false")) {
        v = new_value(PBR_JSON_BOOL);
        if (!v) { fail(ps, "out of memory"); return NULL; }
        v->boolean = is_true;
        return v;
      }
      break;
    }
    case 'n':
      if (match_word(ps, "null")) {
        v = new_value(PBR_JSON_NULL);
        if (!v) fail(ps, "out of memory");
        return v;
      }
      break;
    default:
      if (*ps->p == '-' || (*ps->p >= '0' && *ps->p <= '9')) return parse_number(ps);
  }
  fail(ps, "invalid value");
  return NULL;
}

PbrJson *pbr_json_parse(const char *text, size_t len, char *err, size_t err_n)
{
  Parser ps;
  PbrJson *v;
  if (err && err_n) err[0] = 0;
  if (!text) return NULL;
  ps.p = ps.start = text;
  ps.end = text + len;
  ps.err = err;
  ps.err_n = err_n;
  /* Tolerate a UTF-8 BOM. */
  if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
      (unsigned char)text[2] == 0xBF)
    ps.p += 3;
  v = parse_value(&ps, 0);
  if (!v) return NULL;
  skip_ws(&ps);
  if (ps.p != ps.end) {
    fail(&ps, "data after the value");
    pbr_json_free(v);
    return NULL;
  }
  return v;
}

const PbrJson *pbr_json_get(const PbrJson *obj, const char *key)
{
  size_t i;
  if (!obj || obj->type != PBR_JSON_OBJECT || !key) return NULL;
  for (i = 0; i < obj->count; i++)
    if (strcmp(obj->keys[i], key) == 0) return obj->items[i];
  return NULL;
}

PbrJson *pbr_json_get_mut(PbrJson *obj, const char *key)
{
  return (PbrJson *)pbr_json_get(obj, key);
}

const PbrJson *pbr_json_at(const PbrJson *arr, size_t i)
{
  if (!arr || arr->type != PBR_JSON_ARRAY || i >= arr->count) return NULL;
  return arr->items[i];
}

const char *pbr_json_string(const PbrJson *v)
{
  return v && v->type == PBR_JSON_STRING ? v->str : NULL;
}

int pbr_json_write_string(PbrBuf *b, const char *s, size_t n)
{
  static const char hex[] = "0123456789abcdef";
  size_t i, run = 0;
  if (!pbr_buf_putc(b, '"')) return 0;
  for (i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    const char *esc = NULL;
    char u[6];
    if (c >= 0x20 && c != '"' && c != '\\') continue;
    if (!pbr_buf_append(b, s + run, i - run)) return 0;
    switch (c) {
      case '"': esc = "\\\""; break;
      case '\\': esc = "\\\\"; break;
      case '\n': esc = "\\n"; break;
      case '\r': esc = "\\r"; break;
      case '\t': esc = "\\t"; break;
      default:
        u[0] = '\\'; u[1] = 'u'; u[2] = '0'; u[3] = '0';
        u[4] = hex[c >> 4]; u[5] = hex[c & 15];
        if (!pbr_buf_append(b, u, 6)) return 0;
    }
    if (esc && !pbr_buf_append(b, esc, strlen(esc))) return 0;
    run = i + 1;
  }
  if (!pbr_buf_append(b, s + run, n - run)) return 0;
  return pbr_buf_putc(b, '"');
}

/* ---------- building / editing ---------- */

PbrJson *pbr_json_new_object(void)
{
  return new_value(PBR_JSON_OBJECT);
}

PbrJson *pbr_json_new_string(const char *s)
{
  PbrJson *v = new_value(PBR_JSON_STRING);
  if (!v) return NULL;
  v->str_len = strlen(s);
  v->str = pbr_strndup(s, v->str_len);
  if (!v->str) {
    free(v);
    return NULL;
  }
  return v;
}

/* Grows a container by one slot (parsed containers carry no spare capacity). */
static int grow(PbrJson *c)
{
  PbrJson **ni = (PbrJson **)realloc(c->items, (c->count + 1) * sizeof *ni);
  if (!ni) return 0;
  c->items = ni;
  if (c->type == PBR_JSON_OBJECT) {
    char **nk = (char **)realloc(c->keys, (c->count + 1) * sizeof *nk);
    if (!nk) return 0;
    c->keys = nk;
  }
  return 1;
}

int pbr_json_object_set(PbrJson *obj, const char *key, PbrJson *val)
{
  size_t i;
  char *k;
  if (!obj || obj->type != PBR_JSON_OBJECT || !key || !val) {
    pbr_json_free(val);
    return 0;
  }
  for (i = 0; i < obj->count; i++) {
    if (strcmp(obj->keys[i], key) == 0) {
      pbr_json_free(obj->items[i]);
      obj->items[i] = val;
      return 1;
    }
  }
  k = pbr_strndup(key, strlen(key));
  if (!k || !grow(obj)) {
    free(k);
    pbr_json_free(val);
    return 0;
  }
  obj->keys[obj->count] = k;
  obj->items[obj->count++] = val;
  return 1;
}

int pbr_json_array_append(PbrJson *arr, PbrJson *val)
{
  if (!arr || arr->type != PBR_JSON_ARRAY || !val || !grow(arr)) {
    pbr_json_free(val);
    return 0;
  }
  arr->items[arr->count++] = val;
  return 1;
}

/* ---------- writing ---------- */

static int write_indent(PbrBuf *b, int depth)
{
  int i;
  if (!pbr_buf_putc(b, '\n')) return 0;
  for (i = 0; i < depth; i++)
    if (!pbr_buf_append(b, "  ", 2)) return 0;
  return 1;
}

static int write_value(PbrBuf *b, const PbrJson *v, int depth)
{
  size_t i;
  int is_obj;
  char num[40];
  switch (v->type) {
    case PBR_JSON_NULL: return pbr_buf_append(b, "null", 4);
    case PBR_JSON_BOOL: return v->boolean ? pbr_buf_append(b, "true", 4) : pbr_buf_append(b, "false", 5);
    case PBR_JSON_NUMBER:
      if (v->raw) return pbr_buf_append(b, v->raw, strlen(v->raw));
      snprintf(num, sizeof num, "%.17g", v->number);
      return pbr_buf_append(b, num, strlen(num));
    case PBR_JSON_STRING: return pbr_json_write_string(b, v->str ? v->str : "", v->str_len);
    case PBR_JSON_ARRAY:
    case PBR_JSON_OBJECT:
      is_obj = v->type == PBR_JSON_OBJECT;
      if (!pbr_buf_putc(b, is_obj ? '{' : '[')) return 0;
      for (i = 0; i < v->count; i++) {
        if (i && !pbr_buf_putc(b, ',')) return 0;
        if (!write_indent(b, depth + 1)) return 0;
        if (is_obj && (!pbr_json_write_string(b, v->keys[i], strlen(v->keys[i])) ||
                       !pbr_buf_append(b, ": ", 2)))
          return 0;
        if (!write_value(b, v->items[i], depth + 1)) return 0;
      }
      if (v->count && !write_indent(b, depth)) return 0;
      return pbr_buf_putc(b, is_obj ? '}' : ']');
  }
  return 0;
}

int pbr_json_write(PbrBuf *b, const PbrJson *v)
{
  return v && write_value(b, v, 0) && pbr_buf_putc(b, '\n');
}
