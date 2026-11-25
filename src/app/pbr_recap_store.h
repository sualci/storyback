#ifndef PBR_RECAP_STORE_H
#define PBR_RECAP_STORE_H

#include <stddef.h>

#include "position/pbr_position_db.h"

/* Phase 5: one saved recap per book, as a small text file
 *   <dir>/<book_id>.txt
 *   "PBRRECAP2 <book_id> <epub_size> <epub_mtime> <created_unix>\n<position>\n<recap text>"
 * A saved recap is only valid for the exact same book, CFI and EPUB file
 * (size + mtime): after reading further, or if the file changed, it is
 * ignored and a new one has to be generated. Never stores the book text. */

typedef struct {
  long long created;  /* unix time of generation */
} PbrRecapStoreInfo;

/* Creates `dir` (and its parent) if needed. Atomic write. Returns 1 on success. */
int pbr_recap_store_save(const char *dir, const PbrBookPosition *book, long long epub_size,
                         long long epub_mtime, const char *text);

/* Returns 1 when a recap for this exact book/position/file exists. When buf
 * is given, copies the recap text (truncated to n-1 bytes). info optional. */
int pbr_recap_store_load(const char *dir, const PbrBookPosition *book, char *buf, size_t n,
                         PbrRecapStoreInfo *info);

/* Deletes every saved recap in `dir` (only files this module writes:
 * <number>.txt and leftover <number>.txt.tmp). Returns how many recaps were
 * deleted (0 when the folder does not exist) or -1 if some could not be. */
int pbr_recap_store_clear(const char *dir);

#endif
