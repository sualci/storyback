#ifndef PBR_CFI_H
#define PBR_CFI_H

#include <stddef.h>

#include "pbr_status.h"

/* EPUB CFI parser for the PocketBook position string
 *   pbr:/webkit?##epubcfi(/6/14!/4/2/36/1:0)
 * (the bare "epubcfi(...)" form is accepted too). Only simple, single-point
 * CFIs with exactly one indirection are supported; ranges (",") temporal and
 * spatial offsets ("~", "@") and nested indirections are rejected. */

#define PBR_CFI_MAX_STEPS 64
#define PBR_CFI_MAX_ID 128

typedef struct {
  unsigned long index;       /* >= 1 */
  int has_assertion;
  char assertion[PBR_CFI_MAX_ID]; /* text before the first unescaped ';' */
} PbrCfiStep;

typedef struct {
  PbrCfiStep pkg[PBR_CFI_MAX_STEPS]; /* steps in the package document */
  size_t npkg;
  int has_indirection;               /* '!' present */
  PbrCfiStep doc[PBR_CFI_MAX_STEPS]; /* steps in the content document */
  size_t ndoc;
  int has_offset;
  unsigned long offset;              /* ':' character offset (UTF-16 units) */
} PbrCfi;

PbrStatus pbr_cfi_parse(const char *position, PbrCfi *out);

/* Document order of two parsed CFIs of the same EPUB: < 0 when `a` comes
 * before `b`, 0 when they are the same point, > 0 when `a` comes after. Steps
 * are compared by index (assertions are ignored); a location is before every
 * location inside it, and a missing character offset counts as 0. */
int pbr_cfi_compare(const PbrCfi *a, const PbrCfi *b);

#endif
