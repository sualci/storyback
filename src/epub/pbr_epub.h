#ifndef PBR_EPUB_H
#define PBR_EPUB_H

#include <stddef.h>

#include "pbr_status.h"

/* Independent EPUB analyzer: no InkView, no UI, no network. Host-testable.
 *
 * Contract: pbr_epub_text_before() returns text only when the position was
 * resolved and verified against the actual EPUB. In every other case it
 * returns an error and no text. It never falls back to an approximate
 * position. */

#define PBR_PATH_MAX 512
#define PBR_ID_MAX 128

typedef struct PbrEpub PbrEpub;

typedef enum {
  PBR_PRECISION_CHAPTER_START = 0, /* CFI selects a spine document only */
  PBR_PRECISION_ELEMENT,           /* CFI selects an element (text before it) */
  PBR_PRECISION_TEXT               /* CFI selects a text offset */
} PbrPrecision;

typedef struct {
  size_t spine_index;          /* 0-based index among all spine itemrefs */
  char idref[PBR_ID_MAX];
  char href[PBR_PATH_MAX];     /* path inside the ZIP */
  PbrPrecision precision;
  char element_id[PBR_ID_MAX]; /* id of the target/parent element, "" if none */
  unsigned long text_offset;   /* UTF-16 units into the text chunk (TEXT only) */
  unsigned long chunk_length;  /* UTF-16 units of that chunk (TEXT only) */
} PbrResolved;

typedef struct {
  /* If the cut falls in the middle of a word, drop the partial word.
   * Default (zero-init) is OFF; use pbr_extract_options_default(). */
  int trim_partial_word;
  /* Hard cap on returned text (bytes). 0 = 16 MiB. */
  size_t max_output_bytes;
} PbrExtractOptions;

typedef struct {
  char *text;     /* NUL-terminated UTF-8, owned by the result */
  size_t length;  /* bytes, without NUL */
  PbrResolved position;
  size_t documents_read; /* spine documents contributing text */
} PbrExtractResult;

PbrExtractOptions pbr_extract_options_default(void);

PbrStatus pbr_epub_open(const char *path, PbrEpub **out);
void pbr_epub_close(PbrEpub *epub);

size_t pbr_epub_spine_count(const PbrEpub *epub);
/* ZIP path of spine item i (all itemrefs, reading order), or NULL. */
const char *pbr_epub_spine_href(const PbrEpub *epub, size_t i);
int pbr_epub_spine_linear(const PbrEpub *epub, size_t i);
const char *pbr_epub_opf_path(const PbrEpub *epub);

/* Resolves and verifies a PocketBook position against the EPUB contents. */
PbrStatus pbr_epub_resolve(PbrEpub *epub, const char *position, PbrResolved *out);

/* Text strictly before the position, in reading order. */
PbrStatus pbr_epub_text_before(PbrEpub *epub, const char *position,
                               const PbrExtractOptions *opts, PbrExtractResult *out);
void pbr_extract_result_free(PbrExtractResult *r);

#endif
