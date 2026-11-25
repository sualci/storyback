#ifndef PBR_TEXT_H
#define PBR_TEXT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

/* printf-style appends into a fixed, caller-owned buffer. Output that does not
 * fit is truncated; the buffer is always NUL-terminated. */

typedef struct {
  char *buf;
  size_t size, used;
} PbrText;

/* Returns 0 (and does nothing) when size == 0. */
static inline int pbr_text_init(PbrText *t, char *buf, size_t size)
{
  t->buf = buf;
  t->size = size;
  t->used = 0;
  if (!size) return 0;
  buf[0] = 0;
  return 1;
}

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static inline void pbr_text_addf(PbrText *t, const char *fmt, ...)
{
  va_list ap;
  int w;
  size_t room;
  if (t->used >= t->size) return;
  room = t->size - t->used;
  va_start(ap, fmt);
  w = vsnprintf(t->buf + t->used, room, fmt, ap);
  va_end(ap);
  if (w > 0) t->used += (size_t)w < room ? (size_t)w : room - 1;
}

#endif
