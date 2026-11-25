#ifndef PBR_STATUS_H
#define PBR_STATUS_H

/* Result codes shared by the EPUB analyzer. Anything other than PBR_OK means
 * "no position/text was produced"; callers must never guess a position. */
typedef enum {
  PBR_OK = 0,
  PBR_ERR_ARG,
  PBR_ERR_NOMEM,
  PBR_ERR_IO,
  PBR_ERR_LIMIT,          /* size/depth limit exceeded */
  PBR_ERR_ZIP,            /* not a readable ZIP */
  PBR_ERR_ZIP_ENTRY,      /* entry missing, unsafe path or unreadable */
  PBR_ERR_DRM,            /* encrypted content (not font obfuscation) */
  PBR_ERR_CONTAINER,      /* container.xml invalid */
  PBR_ERR_OPF,            /* OPF/manifest/spine invalid */
  PBR_ERR_XML,            /* malformed (X)HTML/XML */
  PBR_ERR_ENCODING,       /* not strict UTF-8 */
  PBR_ERR_CFI_FORMAT,     /* not pbr:/webkit?##epubcfi(...) */
  PBR_ERR_CFI_SYNTAX,     /* malformed CFI */
  PBR_ERR_CFI_UNSUPPORTED,/* range, temporal/spatial, nested indirection */
  PBR_ERR_CFI_NO_DOCUMENT,/* CFI does not point into a content document */
  PBR_ERR_CFI_SPINE,      /* package steps do not designate a spine itemref */
  PBR_ERR_CFI_ASSERTION,  /* [id] assertion does not match the document */
  PBR_ERR_CFI_NOT_FOUND,  /* step does not exist in the document */
  PBR_ERR_CFI_OFFSET,     /* offset outside the text, or inside a surrogate */
  PBR_ERR_CFI_AMBIGUOUS,  /* offset cannot be counted reliably */
  PBR_ERR_NOT_CONTENT,    /* position inside head/script/style */
  PBR_ERR_INTERNAL
} PbrStatus;

const char *pbr_status_string(PbrStatus s);

#endif
