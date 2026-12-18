#include "app/pbr_recap_store.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "epub/pbr_cfi.h"

#define STORE_MAGIC "PBRRECAP3"
#define STORE_MAGIC_V2 "PBRRECAP2" /* no page fields; still read */

/* Creates `dir` and its parent (e.g. storyback/ then storyback/recaps/). */
static int make_dirs(const char *dir)
{
  char parent[700];
  char *slash;
  if (snprintf(parent, sizeof parent, "%s", dir) >= (int)sizeof parent) return 0;
  slash = strrchr(parent, '/');
  if (slash && slash != parent) {
    *slash = 0;
    if (mkdir(parent, 0755) != 0 && errno != EEXIST) return 0;
  }
  return mkdir(dir, 0755) == 0 || errno == EEXIST;
}

static int file_path(const char *dir, long book_id, char *out, size_t n)
{
  return dir && snprintf(out, n, "%s/%ld.txt", dir, book_id) < (int)n;
}

int pbr_recap_store_save(const char *dir, const PbrBookPosition *book, long long epub_size,
                         long long epub_mtime, const char *text)
{
  char path[700], tmp[720];
  FILE *f;
  int ok;

  if (!dir || !book || !text || !book->position[0] || strchr(book->position, '\n')) return 0;
  if (!make_dirs(dir)) return 0;
  if (!file_path(dir, book->book_id, path, sizeof path)) return 0;
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  if (!(f = fopen(tmp, "wb"))) return 0;
  ok = fprintf(f, "%s %ld %lld %lld %lld %ld %ld\n%s\n", STORE_MAGIC, book->book_id, epub_size, epub_mtime,
               (long long)time(NULL), book->cpage, book->npage, book->position) > 0 &&
       fputs(text, f) >= 0;
  ok = fclose(f) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    remove(tmp);
    return 0;
  }
  return 1;
}

/* 1 when the saved position comes strictly before the current one. Anything
 * that cannot be parsed counts as "not before": the recap is not shown. */
static int position_before(const char *saved, const char *current)
{
  PbrCfi a, b;
  return pbr_cfi_parse(saved, &a) == PBR_OK && pbr_cfi_parse(current, &b) == PBR_OK &&
         pbr_cfi_compare(&a, &b) < 0;
}

static int load_recap(const char *dir, const PbrBookPosition *book, char *buf, size_t n,
                      PbrRecapStoreInfo *info, int allow_earlier)
{
  char path[700], header[200], position[1100], magic[16];
  long id = 0, cpage = -1, npage = -1;
  long long size = 0, mtime = 0, created = 0;
  struct stat sb;
  size_t plen, got;
  int fields, current;
  FILE *f;

  if (buf && n) buf[0] = 0;
  if (!book || !book->path[0] || !file_path(dir, book->book_id, path, sizeof path)) return 0;
  /* Most books have no recap: try the file first, then look at the EPUB. */
  if (!(f = fopen(path, "rb"))) return 0;
  if (stat(book->path, &sb) != 0) {
    fclose(f);
    return 0;
  }
  if (!fgets(header, sizeof header, f) ||
      (fields = sscanf(header, "%15s %ld %lld %lld %lld %ld %ld", magic, &id, &size, &mtime, &created,
                       &cpage, &npage)) < 5 ||
      !((strcmp(magic, STORE_MAGIC) == 0 && fields == 7) || strcmp(magic, STORE_MAGIC_V2) == 0) ||
      !fgets(position, sizeof position, f)) {
    fclose(f);
    return 0;
  }
  if (strcmp(magic, STORE_MAGIC_V2) == 0) cpage = npage = -1;
  plen = strlen(position);
  if (plen && position[plen - 1] == '\n') position[--plen] = 0;
  current = strcmp(position, book->position) == 0;
  if (id != book->book_id || size != (long long)sb.st_size || mtime != (long long)sb.st_mtime ||
      !(current || (allow_earlier && position_before(position, book->position)))) {
    fclose(f);
    return 0;
  }
  if (buf && n) {
    got = fread(buf, 1, n - 1, f);
    buf[got] = 0;
    if (!got) {
      fclose(f);
      return 0;
    }
  } else if (fgetc(f) == EOF) {
    fclose(f);
    return 0;
  }
  fclose(f);
  if (info) {
    info->created = created;
    info->cpage = cpage;
    info->npage = npage;
    info->current = current;
    /* A position too long for info (never saved by this module) is left out:
     * a cut CFI would point somewhere else. */
    if (plen < sizeof info->position) memcpy(info->position, position, plen + 1);
    else info->position[0] = 0;
  }
  return 1;
}

int pbr_recap_store_load(const char *dir, const PbrBookPosition *book, char *buf, size_t n,
                         PbrRecapStoreInfo *info)
{
  return load_recap(dir, book, buf, n, info, 0);
}

int pbr_recap_store_load_latest(const char *dir, const PbrBookPosition *book, char *buf, size_t n,
                                PbrRecapStoreInfo *info)
{
  return load_recap(dir, book, buf, n, info, 1);
}

/* 1 for "<digits>.txt" (a recap) or "<digits>.txt.tmp" (an interrupted save). */
static int is_store_file(const char *name, int *is_recap)
{
  const char *p = name;
  if (*p == '-') p++;
  if (*p < '0' || *p > '9') return 0;
  while (*p >= '0' && *p <= '9') p++;
  *is_recap = strcmp(p, ".txt") == 0;
  return *is_recap || strcmp(p, ".txt.tmp") == 0;
}

size_t pbr_recap_store_ids(const char *dir, long *ids, size_t max)
{
  DIR *d;
  struct dirent *ent;
  size_t count = 0;
  int is_recap;

  if (!dir || !ids || !(d = opendir(dir))) return 0;
  while (count < max && (ent = readdir(d)) != NULL)
    if (is_store_file(ent->d_name, &is_recap) && is_recap) ids[count++] = strtol(ent->d_name, NULL, 10);
  closedir(d);
  return count;
}

int pbr_recap_store_remove(const char *dir, long book_id)
{
  char path[700];
  if (!file_path(dir, book_id, path, sizeof path)) return 0;
  return remove(path) == 0 || errno == ENOENT;
}

size_t pbr_recap_store_prune(const char *dir, const long *ids, const PbrBookState *states, size_t n)
{
  size_t i, removed = 0;
  for (i = 0; i < n; i++)
    if (states[i] != PBR_BOOK_KEEP && pbr_recap_store_remove(dir, ids[i])) removed++;
  return removed;
}

int pbr_recap_store_clear(const char *dir)
{
  DIR *d;
  struct dirent *ent;
  char path[700];
  int deleted = 0, failed = 0, is_recap;

  if (!dir || !(d = opendir(dir))) return dir && errno == ENOENT ? 0 : -1;
  while ((ent = readdir(d)) != NULL) {
    if (!is_store_file(ent->d_name, &is_recap)) continue;
    if (snprintf(path, sizeof path, "%s/%s", dir, ent->d_name) >= (int)sizeof path || remove(path) != 0)
      failed = 1;
    else if (is_recap)
      deleted++;
  }
  closedir(d);
  return failed ? -1 : deleted;
}
