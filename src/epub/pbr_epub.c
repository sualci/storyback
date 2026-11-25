#include "pbr_epub.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../third_party/miniz/miniz.h"
#include "../common/pbr_buf.h"
#include "../common/pbr_utf8.h"
#include "pbr_cfi.h"
#include "pbr_xml.h"

#define PBR_MAX_ENTRY_BYTES (32u * 1024u * 1024u)
#define PBR_DEFAULT_MAX_OUTPUT (16u * 1024u * 1024u)

typedef struct {
  char *id;
  char *href;  /* normalized ZIP path, NULL if external/unsafe */
  char *media;
} ManifestItem;

typedef struct {
  const PbrXmlNode *node; /* the <itemref> element */
  char *idref;
  const ManifestItem *item;
  int linear;
} SpineItem;

struct PbrEpub {
  mz_zip_archive zip;
  int zip_open;
  char *opf_path;
  char *opf_dir;
  PbrXmlDoc *opf;
  const PbrXmlNode *package;
  const PbrXmlNode *spine_el;
  ManifestItem *manifest;
  size_t nmanifest;
  SpineItem *spine;
  size_t nspine;
};

PbrExtractOptions pbr_extract_options_default(void)
{
  PbrExtractOptions o;
  o.trim_partial_word = 1;
  o.max_output_bytes = 0;
  return o;
}

/* ---------- paths and ZIP access ---------- */

static int hexval(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* Resolves an href against `dir` ("" or ending in '/'). *external is set for
 * URLs with a scheme. '..' above the ZIP root is rejected. */
static PbrStatus resolve_path(const char *dir, const char *href, char **out, int *external)
{
  size_t n = 0, i, hl = strlen(href);
  char *dec, *comb, *res;
  size_t rl = 0;
  const char *p;

  *external = 0;
  *out = NULL;
  while (n < hl && href[n] != '#' && href[n] != '?') n++;
  {
    size_t k;
    for (k = 0; k < n; k++) {
      if (href[k] == '/') break;
      if (href[k] == ':') { *external = 1; return PBR_OK; }
    }
  }
  if (n == 0) return PBR_ERR_ZIP_ENTRY;
  dec = (char *)malloc(n + 1);
  if (!dec) return PBR_ERR_NOMEM;
  for (i = 0, hl = 0; i < n; i++) {
    char c = href[i];
    if (c == '%') {
      int h1, h2;
      if (i + 2 >= n) { free(dec); return PBR_ERR_ZIP_ENTRY; }
      h1 = hexval(href[i + 1]);
      h2 = hexval(href[i + 2]);
      if (h1 < 0 || h2 < 0) { free(dec); return PBR_ERR_ZIP_ENTRY; }
      c = (char)(h1 * 16 + h2);
      i += 2;
    }
    if (c == '\0' || c == '\\') { free(dec); return PBR_ERR_ZIP_ENTRY; }
    dec[hl++] = c;
  }
  dec[hl] = '\0';

  comb = (char *)malloc(strlen(dir) + hl + 2);
  res = (char *)malloc(strlen(dir) + hl + 2);
  if (!comb || !res) { free(dec); free(comb); free(res); return PBR_ERR_NOMEM; }
  if (dec[0] == '/') comb[0] = '\0';
  else strcpy(comb, dir);
  strcat(comb, dec);
  free(dec);

  res[0] = '\0';
  p = comb;
  while (*p) {
    size_t sl = 0;
    while (p[sl] && p[sl] != '/') sl++;
    if (sl == 0 || (sl == 1 && p[0] == '.')) {
      /* skip */
    } else if (sl == 2 && p[0] == '.' && p[1] == '.') {
      if (rl == 0) { free(comb); free(res); return PBR_ERR_ZIP_ENTRY; }
      while (rl > 0 && res[rl - 1] != '/') rl--;
      if (rl > 0) rl--;
      while (rl > 0 && res[rl - 1] != '/') rl--;
      res[rl] = '\0';
    } else {
      memcpy(res + rl, p, sl);
      rl += sl;
      res[rl++] = '/';
      res[rl] = '\0';
    }
    p += sl;
    if (*p == '/') p++;
  }
  free(comb);
  if (rl == 0) { free(res); return PBR_ERR_ZIP_ENTRY; }
  res[rl - 1] = '\0'; /* drop trailing '/' */
  *out = res;
  return PBR_OK;
}

static PbrStatus read_entry(PbrEpub *e, const char *name, char **data, size_t *size)
{
  int idx;
  mz_zip_archive_file_stat st;
  char *buf;
  *data = NULL;
  idx = mz_zip_reader_locate_file(&e->zip, name, NULL, 0);
  if (idx < 0) return PBR_ERR_ZIP_ENTRY;
  if (!mz_zip_reader_file_stat(&e->zip, (mz_uint)idx, &st)) return PBR_ERR_ZIP;
  if (st.m_is_directory || st.m_is_encrypted || !st.m_is_supported) return PBR_ERR_ZIP_ENTRY;
  if (st.m_uncomp_size > PBR_MAX_ENTRY_BYTES) return PBR_ERR_LIMIT;
  buf = (char *)malloc((size_t)st.m_uncomp_size + 1);
  if (!buf) return PBR_ERR_NOMEM;
  if (!mz_zip_reader_extract_to_mem(&e->zip, (mz_uint)idx, buf, (size_t)st.m_uncomp_size, 0)) {
    free(buf);
    return PBR_ERR_ZIP_ENTRY; /* includes CRC failures */
  }
  buf[st.m_uncomp_size] = '\0';
  *data = buf;
  *size = (size_t)st.m_uncomp_size;
  return PBR_OK;
}

static PbrStatus read_xml_entry(PbrEpub *e, const char *name, PbrXmlDoc **doc)
{
  char *data;
  size_t size;
  PbrStatus st = read_entry(e, name, &data, &size);
  if (st != PBR_OK) return st;
  st = pbr_xml_parse(data, size, doc);
  free(data);
  return st;
}

/* ---------- open ---------- */

static const PbrXmlNode *find_descendant(const PbrXmlNode *n, const char *local)
{
  size_t i;
  if (pbr_xml_local_is(n, local)) return n;
  for (i = 0; i < n->nchildren; i++) {
    if (!n->children[i]->is_text) {
      const PbrXmlNode *r = find_descendant(n->children[i], local);
      if (r) return r;
    }
  }
  return NULL;
}

static int is_font_obfuscation(const char *alg)
{
  return strcmp(alg, "http://www.idpf.org/2008/embedding") == 0 ||
         strcmp(alg, "http://ns.adobe.com/pdf/enc#RC") == 0;
}

static int has_non_font_encryption(const PbrXmlNode *n)
{
  size_t i;
  if (pbr_xml_local_is(n, "EncryptionMethod")) {
    const char *alg = pbr_xml_attr(n, "Algorithm");
    if (!alg || !is_font_obfuscation(alg)) return 1;
  }
  for (i = 0; i < n->nchildren; i++)
    if (!n->children[i]->is_text && has_non_font_encryption(n->children[i])) return 1;
  return 0;
}

static PbrStatus check_drm(PbrEpub *e)
{
  PbrXmlDoc *doc = NULL;
  PbrStatus st;
  int bad;
  if (mz_zip_reader_locate_file(&e->zip, "META-INF/rights.xml", NULL, 0) >= 0) return PBR_ERR_DRM;
  if (mz_zip_reader_locate_file(&e->zip, "META-INF/encryption.xml", NULL, 0) < 0) return PBR_OK;
  st = read_xml_entry(e, "META-INF/encryption.xml", &doc);
  if (st != PBR_OK) return PBR_ERR_DRM; /* cannot prove it is only font obfuscation */
  bad = has_non_font_encryption(doc->root);
  pbr_xml_free(doc);
  return bad ? PBR_ERR_DRM : PBR_OK;
}

static int is_xhtml_media(const char *m)
{
  return m && (strcmp(m, "application/xhtml+xml") == 0 || strcmp(m, "text/html") == 0);
}

static void free_internal(PbrEpub *e)
{
  size_t i;
  for (i = 0; i < e->nmanifest; i++) {
    free(e->manifest[i].id);
    free(e->manifest[i].href);
    free(e->manifest[i].media);
  }
  for (i = 0; i < e->nspine; i++) free(e->spine[i].idref);
  free(e->manifest);
  free(e->spine);
  free(e->opf_path);
  free(e->opf_dir);
  pbr_xml_free(e->opf);
  if (e->zip_open) mz_zip_reader_end(&e->zip);
}

void pbr_epub_close(PbrEpub *e)
{
  if (!e) return;
  free_internal(e);
  free(e);
}

static PbrStatus load_package(PbrEpub *e)
{
  const PbrXmlNode *manifest = NULL, *spine = NULL, *pkg;
  size_t i, nm = 0, ns = 0;

  pkg = e->opf->root;
  if (!pbr_xml_local_is(pkg, "package")) return PBR_ERR_OPF;
  e->package = pkg;
  for (i = 0; i < pkg->nchildren; i++) {
    const PbrXmlNode *c = pkg->children[i];
    if (c->is_text) continue;
    if (!manifest && pbr_xml_local_is(c, "manifest")) manifest = c;
    else if (!spine && pbr_xml_local_is(c, "spine")) spine = c;
  }
  if (!manifest || !spine) return PBR_ERR_OPF;
  e->spine_el = spine;

  for (i = 0; i < manifest->nchildren; i++)
    if (pbr_xml_local_is(manifest->children[i], "item")) nm++;
  for (i = 0; i < spine->nchildren; i++)
    if (pbr_xml_local_is(spine->children[i], "itemref")) ns++;
  if (ns == 0) return PBR_ERR_OPF;
  e->manifest = (ManifestItem *)calloc(nm ? nm : 1, sizeof(ManifestItem));
  e->spine = (SpineItem *)calloc(ns, sizeof(SpineItem));
  if (!e->manifest || !e->spine) return PBR_ERR_NOMEM;

  for (i = 0; i < manifest->nchildren; i++) {
    const PbrXmlNode *it = manifest->children[i];
    const char *id, *href, *media;
    ManifestItem *m;
    int external = 0;
    PbrStatus st;
    if (!pbr_xml_local_is(it, "item")) continue;
    id = pbr_xml_attr(it, "id");
    href = pbr_xml_attr(it, "href");
    media = pbr_xml_attr(it, "media-type");
    if (!id || !href) return PBR_ERR_OPF;
    m = &e->manifest[e->nmanifest++];
    m->id = pbr_strndup(id, strlen(id));
    m->media = media ? pbr_strndup(media, strlen(media)) : NULL;
    if (!m->id || (media && !m->media)) return PBR_ERR_NOMEM;
    st = resolve_path(e->opf_dir, href, &m->href, &external);
    if (st == PBR_ERR_NOMEM) return st;
    if (st != PBR_OK || external) m->href = NULL; /* unusable; fails only if needed */
  }

  for (i = 0; i < spine->nchildren; i++) {
    const PbrXmlNode *ir = spine->children[i];
    const char *idref, *linear;
    size_t k;
    SpineItem *s;
    if (!pbr_xml_local_is(ir, "itemref")) continue;
    idref = pbr_xml_attr(ir, "idref");
    if (!idref) return PBR_ERR_OPF;
    s = &e->spine[e->nspine++];
    s->node = ir;
    s->idref = pbr_strndup(idref, strlen(idref));
    if (!s->idref) return PBR_ERR_NOMEM;
    for (k = 0; k < e->nmanifest; k++) {
      if (strcmp(e->manifest[k].id, idref) == 0) { s->item = &e->manifest[k]; break; }
    }
    if (!s->item) return PBR_ERR_OPF;
    linear = pbr_xml_attr(ir, "linear");
    s->linear = !(linear && strcmp(linear, "no") == 0);
  }
  return PBR_OK;
}

PbrStatus pbr_epub_open(const char *path, PbrEpub **out)
{
  PbrEpub *e;
  PbrStatus st;
  PbrXmlDoc *cont = NULL;
  const PbrXmlNode *rf;
  const char *full;
  int external = 0;
  char *opf_path = NULL;
  char *slash;

  if (!path || !out) return PBR_ERR_ARG;
  *out = NULL;
  e = (PbrEpub *)calloc(1, sizeof(*e));
  if (!e) return PBR_ERR_NOMEM;
  if (!mz_zip_reader_init_file(&e->zip, path, 0)) {
    free(e);
    return PBR_ERR_ZIP;
  }
  e->zip_open = 1;

  st = check_drm(e);
  if (st != PBR_OK) goto fail;

  st = read_xml_entry(e, "META-INF/container.xml", &cont);
  if (st == PBR_ERR_ZIP_ENTRY || st == PBR_ERR_XML || st == PBR_ERR_ENCODING) st = PBR_ERR_CONTAINER;
  if (st != PBR_OK) goto fail;
  rf = find_descendant(cont->root, "rootfile");
  full = rf ? pbr_xml_attr(rf, "full-path") : NULL;
  if (!full) { st = PBR_ERR_CONTAINER; goto fail; }
  st = resolve_path("", full, &opf_path, &external);
  if (st == PBR_ERR_NOMEM) goto fail;
  if (st != PBR_OK || external) { st = PBR_ERR_CONTAINER; goto fail; }
  pbr_xml_free(cont);
  cont = NULL;

  e->opf_path = opf_path;
  opf_path = NULL;
  slash = strrchr(e->opf_path, '/');
  e->opf_dir = slash ? pbr_strndup(e->opf_path, (size_t)(slash - e->opf_path) + 1) : pbr_strndup("", 0);
  if (!e->opf_dir) { st = PBR_ERR_NOMEM; goto fail; }

  st = read_xml_entry(e, e->opf_path, &e->opf);
  if (st == PBR_ERR_ZIP_ENTRY || st == PBR_ERR_XML || st == PBR_ERR_ENCODING) st = PBR_ERR_OPF;
  if (st != PBR_OK) goto fail;
  st = load_package(e);
  if (st != PBR_OK) goto fail;

  *out = e;
  return PBR_OK;

fail:
  pbr_xml_free(cont);
  free(opf_path);
  pbr_epub_close(e);
  return st;
}

size_t pbr_epub_spine_count(const PbrEpub *e) { return e ? e->nspine : 0; }

const char *pbr_epub_spine_href(const PbrEpub *e, size_t i)
{
  return (e && i < e->nspine) ? e->spine[i].item->href : NULL;
}

int pbr_epub_spine_linear(const PbrEpub *e, size_t i)
{
  return (e && i < e->nspine) ? e->spine[i].linear : 0;
}

const char *pbr_epub_opf_path(const PbrEpub *e) { return e ? e->opf_path : NULL; }

/* ---------- locating the CFI ---------- */

enum { KIND_NONE = 0, KIND_ELEMENT = 1, KIND_CHUNK = 2 };

typedef struct {
  PbrResolved res;
  size_t spine_i;
  PbrXmlDoc *doc;
  int kind;
  const PbrXmlNode *parent;
  size_t ord;            /* element ordinal (ELEMENT) or chunk index (CHUNK) */
  unsigned long offset;  /* UTF-16 units into chunk */
} Located;

static PbrStatus load_spine_doc(PbrEpub *e, size_t i, PbrXmlDoc **doc)
{
  const ManifestItem *m = e->spine[i].item;
  if (!m->href) return PBR_ERR_ZIP_ENTRY;
  return read_xml_entry(e, m->href, doc);
}

static int is_skipped_element(const PbrXmlNode *n)
{
  return pbr_xml_local_is(n, "head") || pbr_xml_local_is(n, "script") || pbr_xml_local_is(n, "style");
}

static PbrStatus chunk_check(const PbrXmlNode *par, size_t chunk, unsigned long offset,
                             unsigned long *total_out)
{
  size_t i, ord = 0;
  unsigned long total = 0, remaining = offset;
  int boundary_done = 0;
  for (i = 0; i < par->nchildren; i++) {
    const PbrXmlNode *c = par->children[i];
    if (!c->is_text) { ord++; continue; }
    if (ord != chunk) continue;
    if (c->has_unknown_entity) return PBR_ERR_CFI_AMBIGUOUS;
    {
      unsigned long nu = (unsigned long)pbr_utf8_utf16_len(c->text, c->text_len);
      if (!boundary_done) {
        if (remaining < nu) {
          size_t b;
          if (!pbr_utf8_prefix_bytes(c->text, c->text_len, remaining, &b)) return PBR_ERR_CFI_OFFSET;
          boundary_done = 1;
        } else if (remaining == nu) {
          boundary_done = 1;
          remaining = nu;
        } else {
          remaining -= nu;
        }
      }
      total += nu;
    }
  }
  if (offset > total) return PBR_ERR_CFI_OFFSET;
  *total_out = total;
  return PBR_OK;
}

static PbrStatus locate(PbrEpub *e, const char *position, Located *loc)
{
  PbrCfi cfi;
  PbrStatus st;
  const PbrXmlNode *spine_child, *first, *cur;
  const SpineItem *si = NULL;
  size_t i;

  memset(loc, 0, sizeof(*loc));
  st = pbr_cfi_parse(position, &cfi);
  if (st != PBR_OK) return st;
  if (!cfi.has_indirection) return PBR_ERR_CFI_NO_DOCUMENT;
  if (cfi.npkg != 2) return PBR_ERR_CFI_SPINE;
  if (cfi.pkg[0].index % 2 != 0 || cfi.pkg[1].index % 2 != 0) return PBR_ERR_CFI_SPINE;

  first = pbr_xml_element_at(e->package, cfi.pkg[0].index / 2);
  if (first != e->spine_el) return PBR_ERR_CFI_SPINE;
  spine_child = pbr_xml_element_at(e->spine_el, cfi.pkg[1].index / 2);
  if (!spine_child || !pbr_xml_local_is(spine_child, "itemref")) return PBR_ERR_CFI_SPINE;
  for (i = 0; i < e->nspine; i++) {
    if (e->spine[i].node == spine_child) { si = &e->spine[i]; loc->spine_i = i; break; }
  }
  if (!si) return PBR_ERR_CFI_SPINE;
  if (cfi.pkg[1].has_assertion && strcmp(cfi.pkg[1].assertion, si->idref) != 0)
    return PBR_ERR_CFI_ASSERTION;
  if (!is_xhtml_media(si->item->media)) return PBR_ERR_CFI_NO_DOCUMENT;

  loc->res.spine_index = loc->spine_i;
  snprintf(loc->res.idref, sizeof(loc->res.idref), "%s", si->idref);
  if (!si->item->href || strlen(si->item->href) >= sizeof(loc->res.href)) return PBR_ERR_ZIP_ENTRY;
  snprintf(loc->res.href, sizeof(loc->res.href), "%s", si->item->href);

  st = load_spine_doc(e, loc->spine_i, &loc->doc);
  if (st != PBR_OK) return st;

  loc->res.precision = PBR_PRECISION_CHAPTER_START;
  loc->kind = KIND_NONE;
  cur = loc->doc->root;

  for (i = 0; i < cfi.ndoc; i++) {
    const PbrCfiStep *step = &cfi.doc[i];
    int last = (i == cfi.ndoc - 1);
    if (step->index % 2 == 1) {
      size_t chunk = (size_t)((step->index - 1) / 2);
      unsigned long total = 0;
      if (!last) return PBR_ERR_CFI_NOT_FOUND;
      if (chunk > pbr_xml_element_count(cur)) return PBR_ERR_CFI_NOT_FOUND;
      loc->kind = KIND_CHUNK;
      loc->parent = cur;
      loc->ord = chunk;
      loc->offset = cfi.has_offset ? cfi.offset : 0;
      st = chunk_check(cur, chunk, loc->offset, &total);
      if (st != PBR_OK) return st;
      loc->res.precision = PBR_PRECISION_TEXT;
      loc->res.text_offset = loc->offset;
      loc->res.chunk_length = total;
      {
        const char *id = pbr_xml_attr(cur, "id");
        if (id) snprintf(loc->res.element_id, sizeof(loc->res.element_id), "%s", id);
      }
    } else {
      const PbrXmlNode *el = pbr_xml_element_at(cur, (size_t)(step->index / 2));
      if (!el) return PBR_ERR_CFI_NOT_FOUND;
      if (step->has_assertion) {
        const char *id = pbr_xml_attr(el, "id");
        if (!id || strcmp(id, step->assertion) != 0) return PBR_ERR_CFI_ASSERTION;
      }
      if (last) {
        const char *id = pbr_xml_attr(el, "id");
        loc->kind = KIND_ELEMENT;
        loc->parent = cur;
        loc->ord = (size_t)(step->index / 2);
        loc->res.precision = PBR_PRECISION_ELEMENT;
        if (id) snprintf(loc->res.element_id, sizeof(loc->res.element_id), "%s", id);
      } else {
        cur = el;
      }
    }
  }

  if (loc->kind != KIND_NONE) {
    const PbrXmlNode *n;
    for (n = loc->parent; n; n = n->parent)
      if (is_skipped_element(n)) return PBR_ERR_NOT_CONTENT;
  }
  return PBR_OK;
}

static void located_free(Located *l)
{
  pbr_xml_free(l->doc);
  l->doc = NULL;
}

PbrStatus pbr_epub_resolve(PbrEpub *e, const char *position, PbrResolved *out)
{
  Located loc;
  PbrStatus st;
  if (!e || !position || !out) return PBR_ERR_ARG;
  st = locate(e, position, &loc);
  if (st == PBR_OK) *out = loc.res;
  else memset(out, 0, sizeof(*out));
  located_free(&loc);
  return st;
}

/* ---------- text extraction ---------- */

typedef struct {
  PbrBuf out;
  int pending_space;
  int pending_break;
  size_t max_out;
  PbrStatus err;
  /* target */
  int kind;
  const PbrXmlNode *t_parent;
  size_t t_ord;
  unsigned long t_remaining;
  int stopped;
  int midword;
} Walk;

static int is_ascii_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

/* Appends up to `limit` UTF-16 units of s. Returns bytes consumed. */
static size_t emit_units(Walk *w, const char *s, size_t len, unsigned long limit)
{
  size_t i = 0;
  unsigned long u = 0;
  while (i < len && u < limit && !w->err) {
    size_t n = pbr_utf8_char_len((unsigned char)s[i]);
    if (n == 1 && is_ascii_ws(s[i])) {
      w->pending_space = 1;
    } else {
      if (w->out.len > 0) {
        if (w->pending_break) {
          if (!pbr_buf_putc(&w->out, '\n')) w->err = PBR_ERR_NOMEM;
        } else if (w->pending_space) {
          if (!pbr_buf_putc(&w->out, ' ')) w->err = PBR_ERR_NOMEM;
        }
      }
      w->pending_break = 0;
      w->pending_space = 0;
      if (!w->err && !pbr_buf_append(&w->out, s + i, n)) w->err = PBR_ERR_NOMEM;
      if (!w->err && w->out.len > w->max_out) w->err = PBR_ERR_LIMIT;
    }
    u += (n == 4) ? 2 : 1;
    i += n;
  }
  return i;
}

static int is_block(const PbrXmlNode *n)
{
  static const char *const names[] = {
    "address", "article", "aside", "blockquote", "body", "br", "dd", "div", "dl", "dt",
    "fieldset", "figcaption", "figure", "footer", "form", "h1", "h2", "h3", "h4", "h5",
    "h6", "header", "hr", "li", "main", "nav", "ol", "p", "pre", "section", "table",
    "tr", "ul", "caption"
  };
  size_t i;
  for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    if (strcmp(n->local, names[i]) == 0) return 1;
  return 0;
}

static int walk_element(Walk *w, const PbrXmlNode *el);

static int walk_children(Walk *w, const PbrXmlNode *par)
{
  size_t i, ord = 0;
  int is_target = (w->kind != KIND_NONE && par == w->t_parent);

  for (i = 0; i < par->nchildren && !w->err; i++) {
    const PbrXmlNode *c = par->children[i];
    if (c->is_text) {
      if (is_target && w->kind == KIND_CHUNK && w->t_ord == ord) {
        unsigned long nu;
        if (w->t_remaining == 0) { w->stopped = 1; return 1; }
        nu = (unsigned long)pbr_utf8_utf16_len(c->text, c->text_len);
        if (w->t_remaining < nu) {
          size_t used = emit_units(w, c->text, c->text_len, w->t_remaining);
          w->midword = (used < c->text_len && !is_ascii_ws(c->text[used]));
          w->t_remaining = 0;
          w->stopped = 1;
          return 1;
        }
        emit_units(w, c->text, c->text_len, nu);
        w->t_remaining -= nu;
        if (w->t_remaining == 0) { w->stopped = 1; return 1; }
        continue;
      }
      emit_units(w, c->text, c->text_len, (unsigned long)-1);
      continue;
    }
    ord++;
    if (is_target) {
      if (w->kind == KIND_ELEMENT && ord == w->t_ord) { w->stopped = 1; return 1; }
      if (w->kind == KIND_CHUNK && ord == w->t_ord + 1) { w->stopped = 1; return 1; }
    }
    if (walk_element(w, c)) return 1;
  }
  if (!w->err && is_target && w->kind == KIND_CHUNK && w->t_ord == ord) {
    w->stopped = 1;
    return 1;
  }
  return w->err != PBR_OK;
}

static int walk_element(Walk *w, const PbrXmlNode *el)
{
  int block, r;
  if (is_skipped_element(el)) return 0;
  block = is_block(el);
  if (block) w->pending_break = 1;
  r = walk_children(w, el);
  if (!r && block) w->pending_break = 1;
  return r;
}

static void trim_partial_word(Walk *w)
{
  while (w->out.len > 0 && w->out.p[w->out.len - 1] != ' ' && w->out.p[w->out.len - 1] != '\n')
    w->out.len--;
  while (w->out.len > 0 && (w->out.p[w->out.len - 1] == ' ' || w->out.p[w->out.len - 1] == '\n'))
    w->out.len--;
  if (w->out.p) w->out.p[w->out.len] = '\0';
}

PbrStatus pbr_epub_text_before(PbrEpub *e, const char *position, const PbrExtractOptions *opts,
                               PbrExtractResult *out)
{
  Located loc;
  Walk w;
  PbrStatus st;
  PbrExtractOptions o;
  size_t i, docs = 0;

  if (!e || !position || !out) return PBR_ERR_ARG;
  memset(out, 0, sizeof(*out));
  o = opts ? *opts : pbr_extract_options_default();

  st = locate(e, position, &loc);
  if (st != PBR_OK) { located_free(&loc); return st; }

  memset(&w, 0, sizeof(w));
  w.max_out = o.max_output_bytes ? o.max_output_bytes : PBR_DEFAULT_MAX_OUTPUT;

  for (i = 0; i < loc.spine_i && st == PBR_OK; i++) {
    PbrXmlDoc *d = NULL;
    const SpineItem *s = &e->spine[i];
    if (!s->linear || !is_xhtml_media(s->item->media)) continue;
    st = load_spine_doc(e, i, &d);
    if (st != PBR_OK) break;
    w.pending_break = 1;
    walk_element(&w, d->root);
    st = w.err;
    pbr_xml_free(d);
    docs++;
  }

  if (st == PBR_OK && loc.kind != KIND_NONE) {
    w.kind = loc.kind;
    w.t_parent = loc.parent;
    w.t_ord = loc.ord;
    w.t_remaining = loc.offset;
    w.pending_break = 1;
    walk_element(&w, loc.doc->root);
    st = w.err;
    /* The target must have been reached; otherwise the output is unproven. */
    if (st == PBR_OK && !w.stopped) st = PBR_ERR_INTERNAL;
    if (st == PBR_OK && o.trim_partial_word && w.midword && !w.pending_space && !w.pending_break)
      trim_partial_word(&w);
    docs++;
  }

  if (st != PBR_OK) {
    pbr_buf_free(&w.out);
    located_free(&loc);
    return st;
  }
  if (!w.out.p && !pbr_buf_reserve(&w.out, 0)) {
    located_free(&loc);
    return PBR_ERR_NOMEM;
  }
  if (w.out.len == 0) w.out.p[0] = '\0';
  out->text = w.out.p;
  out->length = w.out.len;
  out->position = loc.res;
  out->documents_read = docs;
  located_free(&loc);
  return PBR_OK;
}

void pbr_extract_result_free(PbrExtractResult *r)
{
  if (!r) return;
  free(r->text);
  memset(r, 0, sizeof(*r));
}
