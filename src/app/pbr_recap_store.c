#include "app/pbr_recap_store.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define STORE_MAGIC "PBRRECAP2"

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
  ok = fprintf(f, "%s %ld %lld %lld %lld\n%s\n", STORE_MAGIC, book->book_id, epub_size, epub_mtime,
               (long long)time(NULL), book->position) > 0 &&
       fputs(text, f) >= 0;
  ok = fclose(f) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    remove(tmp);
    return 0;
  }
  return 1;
}

int pbr_recap_store_load(const char *dir, const PbrBookPosition *book, char *buf, size_t n,
                         PbrRecapStoreInfo *info)
{
  char path[700], header[160], position[1100], magic[16];
  long id = 0;
  long long size = 0, mtime = 0, created = 0;
  struct stat sb;
  size_t plen, got;
  FILE *f;

  if (buf && n) buf[0] = 0;
  if (!book || !book->path[0] || !file_path(dir, book->book_id, path, sizeof path)) return 0;
  if (stat(book->path, &sb) != 0) return 0;
  if (!(f = fopen(path, "rb"))) return 0;
  if (!fgets(header, sizeof header, f) ||
      sscanf(header, "%15s %ld %lld %lld %lld", magic, &id, &size, &mtime, &created) != 5 ||
      strcmp(magic, STORE_MAGIC) != 0 || !fgets(position, sizeof position, f)) {
    fclose(f);
    return 0;
  }
  plen = strlen(position);
  if (plen && position[plen - 1] == '\n') position[--plen] = 0;
  if (id != book->book_id || size != (long long)sb.st_size || mtime != (long long)sb.st_mtime ||
      strcmp(position, book->position) != 0) {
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
  if (info) info->created = created;
  return 1;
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
