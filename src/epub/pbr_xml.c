#include "pbr_xml.h"

#include <ctype.h>
#include <string.h>

#include "../common/pbr_buf.h"
#include "../common/pbr_utf8.h"

#define PBR_XML_MAX_NODES 2000000u

const char *pbr_status_string(PbrStatus s)
{
  switch (s) {
  case PBR_OK: return "ok";
  case PBR_ERR_ARG: return "invalid argument";
  case PBR_ERR_NOMEM: return "out of memory";
  case PBR_ERR_IO: return "I/O error";
  case PBR_ERR_LIMIT: return "size or depth limit exceeded";
  case PBR_ERR_ZIP: return "not a readable ZIP/EPUB";
  case PBR_ERR_ZIP_ENTRY: return "ZIP entry missing, unsafe or unreadable";
  case PBR_ERR_DRM: return "encrypted/DRM content not supported";
  case PBR_ERR_CONTAINER: return "invalid META-INF/container.xml";
  case PBR_ERR_OPF: return "invalid OPF package, manifest or spine";
  case PBR_ERR_XML: return "malformed XML/XHTML";
  case PBR_ERR_ENCODING: return "document is not strict UTF-8";
  case PBR_ERR_CFI_FORMAT: return "position is not pbr:/webkit?##epubcfi(...)";
  case PBR_ERR_CFI_SYNTAX: return "malformed CFI";
  case PBR_ERR_CFI_UNSUPPORTED: return "unsupported CFI feature";
  case PBR_ERR_CFI_NO_DOCUMENT: return "CFI does not point into a content document";
  case PBR_ERR_CFI_SPINE: return "CFI package steps do not select a spine itemref";
  case PBR_ERR_CFI_ASSERTION: return "CFI assertion does not match the document";
  case PBR_ERR_CFI_NOT_FOUND: return "CFI step not found in document";
  case PBR_ERR_CFI_OFFSET: return "CFI text offset is invalid";
  case PBR_ERR_CFI_AMBIGUOUS: return "CFI text offset cannot be counted reliably";
  case PBR_ERR_NOT_CONTENT: return "position is inside non-content element";
  case PBR_ERR_INTERNAL: return "internal error";
  }
  return "unknown error";
}

/* ---------- entities ---------- */

typedef struct {
  const char *name;
  unsigned long cp;
} Entity;

static const char *const LATIN1_A0[] = {
  "nbsp", "iexcl", "cent", "pound", "curren", "yen", "brvbar", "sect",
  "uml", "copy", "ordf", "laquo", "not", "shy", "reg", "macr",
  "deg", "plusmn", "sup2", "sup3", "acute", "micro", "para", "middot",
  "cedil", "sup1", "ordm", "raquo", "frac14", "frac12", "frac34", "iquest",
  "Agrave", "Aacute", "Acirc", "Atilde", "Auml", "Aring", "AElig", "Ccedil",
  "Egrave", "Eacute", "Ecirc", "Euml", "Igrave", "Iacute", "Icirc", "Iuml",
  "ETH", "Ntilde", "Ograve", "Oacute", "Ocirc", "Otilde", "Ouml", "times",
  "Oslash", "Ugrave", "Uacute", "Ucirc", "Uuml", "Yacute", "THORN", "szlig",
  "agrave", "aacute", "acirc", "atilde", "auml", "aring", "aelig", "ccedil",
  "egrave", "eacute", "ecirc", "euml", "igrave", "iacute", "icirc", "iuml",
  "eth", "ntilde", "ograve", "oacute", "ocirc", "otilde", "ouml", "divide",
  "oslash", "ugrave", "uacute", "ucirc", "uuml", "yacute", "thorn", "yuml"
};

static const Entity OTHER_ENTITIES[] = {
  {"quot", 0x22}, {"amp", 0x26}, {"apos", 0x27}, {"lt", 0x3C}, {"gt", 0x3E},
  {"OElig", 0x152}, {"oelig", 0x153}, {"Scaron", 0x160}, {"scaron", 0x161},
  {"Yuml", 0x178}, {"fnof", 0x192}, {"circ", 0x2C6}, {"tilde", 0x2DC},
  {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009}, {"zwnj", 0x200C},
  {"zwj", 0x200D}, {"lrm", 0x200E}, {"rlm", 0x200F}, {"ndash", 0x2013},
  {"mdash", 0x2014}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"sbquo", 0x201A},
  {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bdquo", 0x201E}, {"dagger", 0x2020},
  {"Dagger", 0x2021}, {"bull", 0x2022}, {"hellip", 0x2026}, {"permil", 0x2030},
  {"prime", 0x2032}, {"Prime", 0x2033}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A},
  {"euro", 0x20AC}, {"trade", 0x2122}, {"larr", 0x2190}, {"rarr", 0x2192},
  {"minus", 0x2212}
};

static int entity_lookup(const char *name, size_t n, unsigned long *cp)
{
  size_t i;
  for (i = 0; i < sizeof(LATIN1_A0) / sizeof(LATIN1_A0[0]); i++) {
    if (strlen(LATIN1_A0[i]) == n && memcmp(LATIN1_A0[i], name, n) == 0) {
      *cp = 0xA0 + (unsigned long)i;
      return 1;
    }
  }
  for (i = 0; i < sizeof(OTHER_ENTITIES) / sizeof(OTHER_ENTITIES[0]); i++) {
    if (strlen(OTHER_ENTITIES[i].name) == n && memcmp(OTHER_ENTITIES[i].name, name, n) == 0) {
      *cp = OTHER_ENTITIES[i].cp;
      return 1;
    }
  }
  return 0;
}

static int put_utf8(PbrBuf *b, unsigned long cp)
{
  char t[4];
  size_t n;
  if (cp < 0x80) { t[0] = (char)cp; n = 1; }
  else if (cp < 0x800) {
    t[0] = (char)(0xC0 | (cp >> 6));
    t[1] = (char)(0x80 | (cp & 0x3F));
    n = 2;
  } else if (cp < 0x10000) {
    t[0] = (char)(0xE0 | (cp >> 12));
    t[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    t[2] = (char)(0x80 | (cp & 0x3F));
    n = 3;
  } else {
    t[0] = (char)(0xF0 | (cp >> 18));
    t[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    t[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    t[3] = (char)(0x80 | (cp & 0x3F));
    n = 4;
  }
  return pbr_buf_append(b, t, n);
}

/* Decodes character data. A lone '&' is a hard XML error; an entity we cannot
 * map becomes U+FFFD and is flagged, because its true length is unknown. */
static PbrStatus decode_chars(const char *s, size_t n, int is_text, PbrBuf *out, int *unknown)
{
  size_t i = 0;
  while (i < n) {
    char c = s[i];
    if (c == '&') {
      size_t j = i + 1;
      unsigned long cp = 0;
      int ok = 0;
      while (j < n && s[j] != ';' && s[j] != '&' && s[j] != '<' && j - i <= 32) j++;
      if (j >= n || s[j] != ';' || j == i + 1) return PBR_ERR_XML;
      if (s[i + 1] == '#') {
        size_t k = i + 2;
        int hex = 0;
        unsigned long v = 0;
        int digits = 0;
        if (k < j && (s[k] == 'x' || s[k] == 'X')) { hex = 1; k++; }
        for (; k < j; k++) {
          int d;
          char ch = s[k];
          if (ch >= '0' && ch <= '9') d = ch - '0';
          else if (hex && ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
          else if (hex && ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
          else { digits = 0; break; }
          v = v * (hex ? 16 : 10) + (unsigned long)d;
          digits++;
          if (v > 0x10FFFF) break;
        }
        if (digits > 0 && k == j && v != 0 && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF)) {
          cp = v;
          ok = 1;
        }
      } else {
        ok = entity_lookup(s + i + 1, j - i - 1, &cp);
      }
      if (!ok) {
        cp = 0xFFFD;
        if (unknown) *unknown = 1;
      }
      if (!put_utf8(out, cp)) return PBR_ERR_NOMEM;
      i = j + 1;
    } else if (c == '\r' && is_text) {
      if (!pbr_buf_putc(out, '\n')) return PBR_ERR_NOMEM;
      i += (i + 1 < n && s[i + 1] == '\n') ? 2 : 1;
    } else {
      if (!pbr_buf_putc(out, c)) return PBR_ERR_NOMEM;
      i++;
    }
  }
  return PBR_OK;
}

/* ---------- DOM ---------- */

static void node_free(PbrXmlNode *n)
{
  size_t i;
  if (!n) return;
  for (i = 0; i < n->nchildren; i++) node_free(n->children[i]);
  for (i = 0; i < n->nattrs; i++) {
    free(n->attrs[i].name);
    free(n->attrs[i].value);
  }
  free(n->attrs);
  free(n->children);
  free(n->name);
  free(n->text);
  free(n);
}

void pbr_xml_free(PbrXmlDoc *doc)
{
  if (!doc) return;
  node_free(doc->root);
  free(doc);
}

const char *pbr_xml_attr(const PbrXmlNode *n, const char *name)
{
  size_t i;
  if (!n || n->is_text) return NULL;
  for (i = 0; i < n->nattrs; i++)
    if (strcmp(n->attrs[i].name, name) == 0) return n->attrs[i].value;
  return NULL;
}

size_t pbr_xml_element_count(const PbrXmlNode *n)
{
  size_t i, c = 0;
  for (i = 0; i < n->nchildren; i++)
    if (!n->children[i]->is_text) c++;
  return c;
}

PbrXmlNode *pbr_xml_element_at(const PbrXmlNode *n, size_t ordinal)
{
  size_t i, c = 0;
  if (ordinal == 0) return NULL;
  for (i = 0; i < n->nchildren; i++) {
    if (!n->children[i]->is_text && ++c == ordinal) return n->children[i];
  }
  return NULL;
}

int pbr_xml_local_is(const PbrXmlNode *n, const char *local)
{
  return n && !n->is_text && strcmp(n->local, local) == 0;
}

typedef struct {
  const char *s;
  size_t len;
  size_t pos;
  PbrXmlNode *root;
  PbrXmlNode *cur;
  size_t depth;
  size_t nodes;
  int root_closed;
} Parser;

static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

static int starts_with(const Parser *p, const char *lit)
{
  size_t n = strlen(lit);
  return p->pos + n <= p->len && memcmp(p->s + p->pos, lit, n) == 0;
}

static const char *find_str(const Parser *p, const char *lit, size_t from)
{
  size_t n = strlen(lit), i;
  if (p->len < n) return NULL;
  for (i = from; i + n <= p->len; i++)
    if (memcmp(p->s + i, lit, n) == 0) return p->s + i;
  return NULL;
}

static PbrXmlNode *node_new(int is_text)
{
  PbrXmlNode *n = (PbrXmlNode *)calloc(1, sizeof(*n));
  if (n) n->is_text = is_text;
  return n;
}

static PbrStatus add_child(Parser *p, PbrXmlNode *parent, PbrXmlNode *c)
{
  if (++p->nodes > PBR_XML_MAX_NODES) { node_free(c); return PBR_ERR_LIMIT; }
  if (parent->nchildren == parent->cap_children) {
    size_t ncap = parent->cap_children ? parent->cap_children * 2 : 4;
    PbrXmlNode **nc = (PbrXmlNode **)realloc(parent->children, ncap * sizeof(*nc));
    if (!nc) { node_free(c); return PBR_ERR_NOMEM; }
    parent->children = nc;
    parent->cap_children = ncap;
  }
  c->parent = parent;
  parent->children[parent->nchildren++] = c;
  return PBR_OK;
}

static PbrStatus skip_doctype(Parser *p)
{
  int bracket = 0;
  char quote = 0;
  p->pos += 9; /* "<!DOCTYPE" */
  while (p->pos < p->len) {
    char c = p->s[p->pos++];
    if (quote) { if (c == quote) quote = 0; continue; }
    if (c == '"' || c == '\'') quote = c;
    else if (c == '[') bracket++;
    else if (c == ']') bracket--;
    else if (c == '>' && bracket <= 0) return PBR_OK;
  }
  return PBR_ERR_XML;
}

static PbrStatus parse_text(Parser *p, size_t end)
{
  const char *s = p->s + p->pos;
  size_t n = end - p->pos;
  PbrXmlNode *t;
  PbrBuf b = {0};
  int unknown = 0;
  PbrStatus st;
  size_t i;

  if (!p->cur) {
    for (i = 0; i < n; i++)
      if (!is_ws(s[i])) return PBR_ERR_XML;
    p->pos = end;
    return PBR_OK;
  }
  st = decode_chars(s, n, 1, &b, &unknown);
  if (st != PBR_OK) { pbr_buf_free(&b); return st; }
  p->pos = end;
  if (b.len == 0) { pbr_buf_free(&b); return PBR_OK; }
  t = node_new(1);
  if (!t) { pbr_buf_free(&b); return PBR_ERR_NOMEM; }
  t->text = b.p;
  t->text_len = b.len;
  t->has_unknown_entity = unknown;
  return add_child(p, p->cur, t);
}

static PbrStatus parse_cdata(Parser *p)
{
  const char *e;
  PbrXmlNode *t;
  size_t start = p->pos + 9;
  e = find_str(p, "]]>", start);
  if (!e || !p->cur) return PBR_ERR_XML;
  t = node_new(1);
  if (!t) return PBR_ERR_NOMEM;
  t->text_len = (size_t)(e - (p->s + start));
  t->text = pbr_strndup(p->s + start, t->text_len);
  if (!t->text) { node_free(t); return PBR_ERR_NOMEM; }
  p->pos = (size_t)(e - p->s) + 3;
  if (t->text_len == 0) { node_free(t); return PBR_OK; }
  return add_child(p, p->cur, t);
}

static PbrStatus parse_start_tag(Parser *p)
{
  size_t i = p->pos + 1, ns;
  PbrXmlNode *el;
  PbrStatus st;
  int selfclose = 0;
  const char *colon;

  if (p->root_closed) return PBR_ERR_XML;
  ns = i;
  while (i < p->len && !is_ws(p->s[i]) && p->s[i] != '/' && p->s[i] != '>' && p->s[i] != '<' && p->s[i] != '=') i++;
  if (i == ns || i >= p->len) return PBR_ERR_XML;
  el = node_new(0);
  if (!el) return PBR_ERR_NOMEM;
  el->name = pbr_strndup(p->s + ns, i - ns);
  if (!el->name) { node_free(el); return PBR_ERR_NOMEM; }
  colon = strchr(el->name, ':');
  el->local = colon ? colon + 1 : el->name;
  if (*el->local == '\0') { node_free(el); return PBR_ERR_XML; }

  for (;;) {
    size_t as, vs;
    char q;
    PbrBuf vb = {0};
    PbrXmlAttr *na;
    while (i < p->len && is_ws(p->s[i])) i++;
    if (i >= p->len) { node_free(el); return PBR_ERR_XML; }
    if (p->s[i] == '>') { i++; break; }
    if (p->s[i] == '/' && i + 1 < p->len && p->s[i + 1] == '>') { selfclose = 1; i += 2; break; }
    as = i;
    while (i < p->len && !is_ws(p->s[i]) && p->s[i] != '=' && p->s[i] != '>' && p->s[i] != '/' && p->s[i] != '<') i++;
    if (i == as) { node_free(el); return PBR_ERR_XML; }
    {
      size_t an = i - as;
      while (i < p->len && is_ws(p->s[i])) i++;
      if (i >= p->len || p->s[i] != '=') { node_free(el); return PBR_ERR_XML; }
      i++;
      while (i < p->len && is_ws(p->s[i])) i++;
      if (i >= p->len || (p->s[i] != '"' && p->s[i] != '\'')) { node_free(el); return PBR_ERR_XML; }
      q = p->s[i++];
      vs = i;
      while (i < p->len && p->s[i] != q) i++;
      if (i >= p->len) { node_free(el); return PBR_ERR_XML; }
      st = decode_chars(p->s + vs, i - vs, 0, &vb, NULL);
      if (st != PBR_OK) { pbr_buf_free(&vb); node_free(el); return st; }
      i++;
      if (!vb.p && !pbr_buf_reserve(&vb, 0)) { node_free(el); return PBR_ERR_NOMEM; }
      if (!vb.p) vb.p = pbr_strndup("", 0);
      na = (PbrXmlAttr *)realloc(el->attrs, (el->nattrs + 1) * sizeof(*na));
      if (!na) { pbr_buf_free(&vb); node_free(el); return PBR_ERR_NOMEM; }
      el->attrs = na;
      el->attrs[el->nattrs].name = pbr_strndup(p->s + as, an);
      el->attrs[el->nattrs].value = vb.p;
      if (!el->attrs[el->nattrs].name) { free(vb.p); node_free(el); return PBR_ERR_NOMEM; }
      el->nattrs++;
    }
  }
  p->pos = i;

  if (!p->cur) {
    if (p->root) { node_free(el); return PBR_ERR_XML; }
    p->root = el;
    p->nodes++;
  } else {
    st = add_child(p, p->cur, el);
    if (st != PBR_OK) return st;
  }
  if (selfclose) {
    if (!p->cur) p->root_closed = 1;
  } else {
    if (++p->depth > PBR_XML_MAX_DEPTH) return PBR_ERR_LIMIT;
    p->cur = el;
  }
  return PBR_OK;
}

static PbrStatus parse_end_tag(Parser *p)
{
  size_t i = p->pos + 2, ns = i;
  size_t n;
  if (!p->cur) return PBR_ERR_XML;
  while (i < p->len && !is_ws(p->s[i]) && p->s[i] != '>') i++;
  n = i - ns;
  if (n != strlen(p->cur->name) || memcmp(p->s + ns, p->cur->name, n) != 0) return PBR_ERR_XML;
  while (i < p->len && is_ws(p->s[i])) i++;
  if (i >= p->len || p->s[i] != '>') return PBR_ERR_XML;
  p->pos = i + 1;
  p->cur = p->cur->parent;
  p->depth--;
  if (!p->cur) p->root_closed = 1;
  return PBR_OK;
}

/* ---------- input encodings ----------
 * EPUB documents must be UTF-8 or UTF-16; older books sometimes declare
 * ISO-8859-1 / Windows-1252 instead. Those are converted to UTF-8 first. Any
 * other encoding, or bytes that do not match the declared one, is rejected:
 * guessing could change character counts and move the reading position. */

static int put_cp(PbrBuf *b, unsigned long cp)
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

static PbrStatus utf16_to_utf8(const unsigned char *s, size_t len, int big_endian, PbrBuf *out)
{
  size_t i;
  if (len % 2) return PBR_ERR_ENCODING;
  for (i = 0; i < len; i += 2) {
    unsigned long cu = big_endian ? (unsigned long)(s[i] << 8 | s[i + 1]) : (unsigned long)(s[i + 1] << 8 | s[i]);
    if (cu >= 0xD800 && cu <= 0xDBFF) {
      unsigned long lo;
      if (i + 3 >= len) return PBR_ERR_ENCODING;
      lo = big_endian ? (unsigned long)(s[i + 2] << 8 | s[i + 3]) : (unsigned long)(s[i + 3] << 8 | s[i + 2]);
      if (lo < 0xDC00 || lo > 0xDFFF) return PBR_ERR_ENCODING;
      cu = 0x10000 + ((cu - 0xD800) << 10) + (lo - 0xDC00);
      i += 2;
    } else if (cu >= 0xDC00 && cu <= 0xDFFF) {
      return PBR_ERR_ENCODING;
    }
    if (!put_cp(out, cu)) return PBR_ERR_NOMEM;
  }
  return PBR_OK;
}

/* Windows-1252 (a superset of the printable ISO-8859-1 range). */
static PbrStatus cp1252_to_utf8(const unsigned char *s, size_t len, PbrBuf *out)
{
  static const unsigned short c1[32] = {
    0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
    0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178};
  size_t i;
  for (i = 0; i < len; i++) {
    unsigned long cp = s[i] >= 0x80 && s[i] < 0xA0 ? c1[s[i] - 0x80] : s[i];
    if (!put_cp(out, cp)) return PBR_ERR_NOMEM;
  }
  return PBR_OK;
}

/* 1 when the XML declaration names a Latin-1 family encoding. */
static int declares_latin1(const char *s, size_t len)
{
  static const char *const names[] = {"iso-8859-1", "iso8859-1", "latin1", "latin-1", "l1",
                                      "windows-1252", "cp1252", "iso-8859-15", "latin-9"};
  char decl[256], *p, *e;
  size_t n, i;
  if (len < 5 || memcmp(s, "<?xml", 5) != 0) return 0;
  n = len < sizeof decl - 1 ? len : sizeof decl - 1;
  memcpy(decl, s, n);
  decl[n] = 0;
  if ((e = strstr(decl, "?>")) != NULL) *e = 0;
  for (p = decl; *p; p++) *p = (char)tolower((unsigned char)*p);
  if (!(p = strstr(decl, "encoding"))) return 0;
  p += 8;
  while (*p == ' ' || *p == '=' || *p == '"' || *p == '\'') p++;
  for (i = 0; i < sizeof names / sizeof names[0]; i++) {
    size_t l = strlen(names[i]);
    if (strncmp(p, names[i], l) == 0 && (p[l] == '"' || p[l] == '\'')) return 1;
  }
  return 0;
}

static PbrStatus parse_utf8(const char *data, size_t len, PbrXmlDoc **out);

PbrStatus pbr_xml_parse(const char *data, size_t len, PbrXmlDoc **out)
{
  const unsigned char *u = (const unsigned char *)data;
  PbrBuf conv = {0, 0, 0};
  PbrStatus st;

  if (!data || !out) return PBR_ERR_ARG;
  *out = NULL;
  if (len >= 2 && ((u[0] == 0xFE && u[1] == 0xFF) || (u[0] == 0xFF && u[1] == 0xFE)))
    st = utf16_to_utf8(u + 2, len - 2, u[0] == 0xFE, &conv);
  else if (!pbr_utf8_valid(data, len) && declares_latin1(data, len))
    st = cp1252_to_utf8(u, len, &conv);
  else
    return parse_utf8(data, len, out);
  if (st == PBR_OK) st = conv.p ? parse_utf8(conv.p, conv.len, out) : PBR_ERR_XML;
  pbr_buf_free(&conv);
  return st;
}

static PbrStatus parse_utf8(const char *data, size_t len, PbrXmlDoc **out)
{
  Parser p;
  PbrStatus st = PBR_OK;
  PbrXmlDoc *doc;

  memset(&p, 0, sizeof(p));
  if (len >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) {
    data += 3;
    len -= 3;
  }
  if (!pbr_utf8_valid(data, len)) return PBR_ERR_ENCODING;
  p.s = data;
  p.len = len;

  while (p.pos < p.len && st == PBR_OK) {
    if (p.s[p.pos] != '<') {
      size_t e = p.pos;
      while (e < p.len && p.s[e] != '<') e++;
      st = parse_text(&p, e);
    } else if (starts_with(&p, "<!--")) {
      const char *e = find_str(&p, "-->", p.pos + 4);
      if (!e) st = PBR_ERR_XML;
      else p.pos = (size_t)(e - p.s) + 3;
    } else if (starts_with(&p, "<![CDATA[")) {
      st = parse_cdata(&p);
    } else if (starts_with(&p, "<?")) {
      const char *e = find_str(&p, "?>", p.pos + 2);
      if (!e) st = PBR_ERR_XML;
      else p.pos = (size_t)(e - p.s) + 2;
    } else if (starts_with(&p, "<!DOCTYPE") || starts_with(&p, "<!doctype")) {
      if (p.root) st = PBR_ERR_XML;
      else st = skip_doctype(&p);
    } else if (starts_with(&p, "</")) {
      st = parse_end_tag(&p);
    } else {
      st = parse_start_tag(&p);
    }
  }
  if (st == PBR_OK && (p.cur || !p.root)) st = PBR_ERR_XML;
  if (st != PBR_OK) {
    node_free(p.root);
    return st;
  }
  doc = (PbrXmlDoc *)calloc(1, sizeof(*doc));
  if (!doc) { node_free(p.root); return PBR_ERR_NOMEM; }
  doc->root = p.root;
  *out = doc;
  return PBR_OK;
}
