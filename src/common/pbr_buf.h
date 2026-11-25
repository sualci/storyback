#ifndef PBR_BUF_H
#define PBR_BUF_H

#include <stdlib.h>
#include <string.h>

/* Header-only growable byte buffer shared by the EPUB analyzer and the AI
 * provider (always NUL-terminated once non-empty). */
typedef struct {
  char *p;
  size_t len;
  size_t cap;
} PbrBuf;

static inline int pbr_buf_reserve(PbrBuf *b, size_t extra)
{
  size_t need = b->len + extra + 1;
  if (need < b->len) return 0;
  if (need > b->cap) {
    size_t ncap = b->cap ? b->cap : 64;
    char *np;
    while (ncap < need) {
      if (ncap > ((size_t)-1) / 2) return 0;
      ncap *= 2;
    }
    np = (char *)realloc(b->p, ncap);
    if (!np) return 0;
    b->p = np;
    b->cap = ncap;
  }
  return 1;
}

static inline int pbr_buf_append(PbrBuf *b, const char *s, size_t n)
{
  if (!pbr_buf_reserve(b, n)) return 0;
  if (n) memcpy(b->p + b->len, s, n);
  b->len += n;
  b->p[b->len] = '\0';
  return 1;
}

static inline int pbr_buf_putc(PbrBuf *b, char c) { return pbr_buf_append(b, &c, 1); }

static inline void pbr_buf_free(PbrBuf *b)
{
  free(b->p);
  b->p = NULL;
  b->len = b->cap = 0;
}

static inline char *pbr_strndup(const char *s, size_t n)
{
  char *d = (char *)malloc(n + 1);
  if (!d) return NULL;
  memcpy(d, s, n);
  d[n] = '\0';
  return d;
}

#endif
