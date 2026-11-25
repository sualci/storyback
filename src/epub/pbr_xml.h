#ifndef PBR_XML_H
#define PBR_XML_H

#include <stddef.h>

#include "pbr_status.h"

/* Minimal strict (X)HTML/XML DOM, just enough for OPF, container.xml and EPUB
 * content documents. Text is stored decoded (UTF-8, HTML named entities,
 * CRLF normalized to LF). Comments and processing instructions are dropped but
 * do not create element nodes, which matches how CFI counts steps. */

typedef struct PbrXmlAttr {
  char *name;
  char *value;
} PbrXmlAttr;

typedef struct PbrXmlNode PbrXmlNode;
struct PbrXmlNode {
  int is_text;
  char *name;        /* element: qualified name as written */
  const char *local; /* element: points inside name, after any prefix */
  PbrXmlAttr *attrs;
  size_t nattrs;
  PbrXmlNode **children;
  size_t nchildren;
  size_t cap_children;
  PbrXmlNode *parent;
  char *text;        /* text node: decoded UTF-8 */
  size_t text_len;
  int has_unknown_entity; /* text node: contained an entity we could not map */
};

typedef struct {
  PbrXmlNode *root;
} PbrXmlDoc;

#define PBR_XML_MAX_DEPTH 256

PbrStatus pbr_xml_parse(const char *data, size_t len, PbrXmlDoc **out);
void pbr_xml_free(PbrXmlDoc *doc);

const char *pbr_xml_attr(const PbrXmlNode *n, const char *name);
/* Number of element children (text nodes excluded). */
size_t pbr_xml_element_count(const PbrXmlNode *n);
/* 1-based element child, or NULL. */
PbrXmlNode *pbr_xml_element_at(const PbrXmlNode *n, size_t ordinal);
int pbr_xml_local_is(const PbrXmlNode *n, const char *local);

#endif
