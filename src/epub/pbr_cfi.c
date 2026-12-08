#include "pbr_cfi.h"

#include <string.h>

#define PBR_CFI_PREFIX "pbr:/webkit?##"
#define PBR_CFI_MAX_NUM 999999999UL

typedef struct {
  const char *s;
  size_t pos;
} Cur;

static PbrStatus read_number(Cur *c, unsigned long *out)
{
  unsigned long v = 0;
  size_t start = c->pos;
  while (c->s[c->pos] >= '0' && c->s[c->pos] <= '9') {
    v = v * 10 + (unsigned long)(c->s[c->pos] - '0');
    if (v > PBR_CFI_MAX_NUM) return PBR_ERR_CFI_SYNTAX;
    c->pos++;
  }
  if (c->pos == start) return PBR_ERR_CFI_SYNTAX;
  if (c->pos - start > 1 && c->s[start] == '0') return PBR_ERR_CFI_SYNTAX;
  *out = v;
  return PBR_OK;
}

/* Reads "[...]" honouring '^' escapes. Keeps the part before the first
 * unescaped ';' (the id), dropping any parameters. */
static PbrStatus read_assertion(Cur *c, int *has, char *buf)
{
  size_t n = 0;
  int in_params = 0;
  if (c->s[c->pos] != '[') return PBR_OK;
  c->pos++;
  for (;;) {
    char ch = c->s[c->pos];
    if (ch == '\0') return PBR_ERR_CFI_SYNTAX;
    c->pos++;
    if (ch == ']') break;
    if (ch == '^') {
      ch = c->s[c->pos];
      if (ch == '\0') return PBR_ERR_CFI_SYNTAX;
      c->pos++;
    } else if (ch == ';') {
      in_params = 1;
      continue;
    }
    if (in_params) continue;
    if (n + 1 >= PBR_CFI_MAX_ID) return PBR_ERR_CFI_SYNTAX;
    buf[n++] = ch;
  }
  buf[n] = '\0';
  if (has) *has = 1;
  return PBR_OK;
}

static PbrStatus read_path(Cur *c, PbrCfiStep *steps, size_t *n)
{
  *n = 0;
  while (c->s[c->pos] == '/') {
    PbrCfiStep *st;
    PbrStatus s;
    if (*n >= PBR_CFI_MAX_STEPS) return PBR_ERR_CFI_SYNTAX;
    st = &steps[(*n)++];
    memset(st, 0, sizeof(*st));
    c->pos++;
    s = read_number(c, &st->index);
    if (s != PBR_OK) return s;
    if (st->index == 0) return PBR_ERR_CFI_SYNTAX;
    s = read_assertion(c, &st->has_assertion, st->assertion);
    if (s != PBR_OK) return s;
  }
  return PBR_OK;
}

PbrStatus pbr_cfi_parse(const char *position, PbrCfi *out)
{
  Cur c;
  size_t len;
  PbrStatus s;
  char dummy[PBR_CFI_MAX_ID];

  if (!position || !out) return PBR_ERR_ARG;
  memset(out, 0, sizeof(*out));
  if (strncmp(position, PBR_CFI_PREFIX, strlen(PBR_CFI_PREFIX)) == 0)
    position += strlen(PBR_CFI_PREFIX);
  if (strncmp(position, "epubcfi(", 8) != 0) return PBR_ERR_CFI_FORMAT;
  len = strlen(position);
  if (len < 10 || position[len - 1] != ')') return PBR_ERR_CFI_SYNTAX;

  c.s = position;
  c.pos = 8;
  s = read_path(&c, out->pkg, &out->npkg);
  if (s != PBR_OK) return s;
  if (out->npkg == 0) return PBR_ERR_CFI_SYNTAX;

  if (c.s[c.pos] == '!') {
    c.pos++;
    out->has_indirection = 1;
    s = read_path(&c, out->doc, &out->ndoc);
    if (s != PBR_OK) return s;
  }
  if (c.s[c.pos] == ':') {
    int has = 0;
    c.pos++;
    s = read_number(&c, &out->offset);
    if (s != PBR_OK) return s;
    out->has_offset = 1;
    s = read_assertion(&c, &has, dummy);
    if (s != PBR_OK) return s;
  }
  if (c.s[c.pos] == '!') return PBR_ERR_CFI_UNSUPPORTED;
  if (c.s[c.pos] == ',' || c.s[c.pos] == '~' || c.s[c.pos] == '@') return PBR_ERR_CFI_UNSUPPORTED;
  if (c.pos != len - 1) return PBR_ERR_CFI_SYNTAX;

  /* An offset only makes sense inside a content document, after a text step. */
  if (out->has_offset && (!out->has_indirection || out->ndoc == 0 || (out->doc[out->ndoc - 1].index % 2) == 0))
    return PBR_ERR_CFI_SYNTAX;
  return PBR_OK;
}

/* Step lists in document order; a list that is a prefix of the other comes first. */
static int compare_steps(const PbrCfiStep *a, size_t na, const PbrCfiStep *b, size_t nb)
{
  size_t i;
  for (i = 0; i < na && i < nb; i++)
    if (a[i].index != b[i].index) return a[i].index < b[i].index ? -1 : 1;
  return na == nb ? 0 : (na < nb ? -1 : 1);
}

int pbr_cfi_compare(const PbrCfi *a, const PbrCfi *b)
{
  unsigned long oa, ob;
  int c = compare_steps(a->pkg, a->npkg, b->pkg, b->npkg);
  if (c) return c;
  if (a->has_indirection != b->has_indirection) return a->has_indirection ? 1 : -1;
  c = compare_steps(a->doc, a->ndoc, b->doc, b->ndoc);
  if (c) return c;
  oa = a->has_offset ? a->offset : 0;
  ob = b->has_offset ? b->offset : 0;
  return oa == ob ? 0 : (oa < ob ? -1 : 1);
}
