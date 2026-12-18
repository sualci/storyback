#ifndef PBR_RECAP_STORE_H
#define PBR_RECAP_STORE_H

#include <stddef.h>

#include "position/pbr_position_db.h"

/* Phase 5: one saved recap per book, as a small text file
 *   <dir>/<book_id>.txt
 *   "PBRRECAP3 <book_id> <epub_size> <epub_mtime> <created_unix> <cpage> <npage>\n<position>\n<recap text>"
 * Files of earlier versions ("PBRRECAP2", without the two page fields) are
 * still read, with the pages unknown. A saved recap is current only for the
 * exact same book, CFI and EPUB file (size + mtime). After reading further it
 * can still be shown as an earlier recap (same book and file, position before
 * the current one), never when the reader went back before it (spoilers).
 * Never stores the book text. */

typedef struct {
  long long created;  /* unix time of generation */
  long cpage, npage;  /* reading page when it was made (display only); -1 if unknown */
  int current;        /* 1: made for this exact position and file */
  char position[1024]; /* the CFI it was made for (to update it with what was read since) */
} PbrRecapStoreInfo;

/* Creates `dir` (and its parent) if needed. Atomic write. Returns 1 on success. */
int pbr_recap_store_save(const char *dir, const PbrBookPosition *book, long long epub_size,
                         long long epub_mtime, const char *text);

/* Returns 1 when a recap for this exact book/position/file exists. When buf
 * is given, copies the recap text (truncated to n-1 bytes). info optional. */
int pbr_recap_store_load(const char *dir, const PbrBookPosition *book, char *buf, size_t n,
                         PbrRecapStoreInfo *info);

/* Like pbr_recap_store_load(), but also accepts the recap of an earlier
 * position of the same book and EPUB file (both CFIs must parse, and the
 * saved one must come strictly before the current one). info->current tells
 * which kind was found. */
int pbr_recap_store_load_latest(const char *dir, const PbrBookPosition *book, char *buf, size_t n,
                                PbrRecapStoreInfo *info);

/* Book ids that have a saved recap in `dir`, up to `max`. Returns how many. */
size_t pbr_recap_store_ids(const char *dir, long *ids, size_t max);

/* Deletes the saved recap of one book. Returns 1 when it is gone (or there
 * was none), 0 when it could not be deleted. */
int pbr_recap_store_remove(const char *dir, long book_id);

/* Deletes the saved recaps of the books whose state (from
 * pbr_position_recent_states()) is FINISHED or GONE; KEEP ones stay. Returns
 * how many were deleted. */
size_t pbr_recap_store_prune(const char *dir, const long *ids, const PbrBookState *states, size_t n);

/* Deletes every saved recap in `dir` (only files this module writes:
 * <number>.txt and leftover <number>.txt.tmp). Returns how many recaps were
 * deleted (0 when the folder does not exist) or -1 if some could not be. */
int pbr_recap_store_clear(const char *dir);

#endif
