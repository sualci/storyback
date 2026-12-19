#ifndef PBR_UTF8_H
#define PBR_UTF8_H

#include <stddef.h>

/* Header-only UTF-8 helpers shared by the EPUB analyzer and the AI provider.
 * Validation is strict: no overlongs, surrogates or code points > U+10FFFF. */

/* 3 when s starts with a UTF-8 byte order mark (EF BB BF), else 0. */
static inline size_t pbr_utf8_bom_len(const char *s, size_t len)
{
  return len >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF
             ? 3
             : 0;
}

/* Byte length announced by a lead byte (no validation). */
static inline size_t pbr_utf8_char_len(unsigned char c)
{
  if (c < 0x80) return 1;
  if (c < 0xE0) return 2;
  if (c < 0xF0) return 3;
  return 4;
}

/* Length of the valid sequence starting at s[0] (n bytes available), or 0
 * when it is invalid or cut by the end of the buffer. */
static inline size_t pbr_utf8_valid_seq(const char *s, size_t n)
{
  unsigned char c = (unsigned char)s[0];
  size_t need, k;
  unsigned long cp;
  if (c < 0x80) return 1;
  if (c >= 0xC2 && c <= 0xDF) { need = 1; cp = c & 0x1F; }
  else if (c >= 0xE0 && c <= 0xEF) { need = 2; cp = c & 0x0F; }
  else if (c >= 0xF0 && c <= 0xF4) { need = 3; cp = c & 0x07; }
  else return 0;
  if (need >= n) return 0;
  for (k = 1; k <= need; k++) {
    unsigned char d = (unsigned char)s[k];
    if ((d & 0xC0) != 0x80) return 0;
    cp = (cp << 6) | (d & 0x3F);
  }
  if (need == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) return 0;
  if (need == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return 0;
  return need + 1;
}

static inline int pbr_utf8_valid(const char *s, size_t len)
{
  size_t i = 0;
  while (i < len) {
    size_t n = pbr_utf8_valid_seq(s + i, len - i);
    if (!n) return 0;
    i += n;
  }
  return 1;
}

/* UTF-16 code units in a valid UTF-8 string. */
static inline size_t pbr_utf8_utf16_len(const char *s, size_t len)
{
  size_t i = 0, units = 0;
  while (i < len) {
    size_t n = pbr_utf8_char_len((unsigned char)s[i]);
    units += (n == 4) ? 2 : 1;
    i += n;
  }
  return units;
}

/* Byte length of the first `units` UTF-16 units; returns 0 and leaves *bytes
 * untouched if `units` exceeds the string or falls inside a surrogate pair. */
static inline int pbr_utf8_prefix_bytes(const char *s, size_t len, size_t units, size_t *bytes)
{
  size_t i = 0, u = 0;
  while (u < units) {
    size_t n;
    if (i >= len) return 0;
    n = pbr_utf8_char_len((unsigned char)s[i]);
    if (n == 4) {
      if (u + 2 > units) return 0;
      u += 2;
    } else {
      u += 1;
    }
    i += n;
  }
  *bytes = i;
  return 1;
}

/* Start offset of the last `max` bytes of s, moved forward to a character
 * boundary (never backwards: the result is at most `max` bytes long). */
static inline size_t pbr_utf8_tail_start(const char *s, size_t len, size_t max)
{
  size_t from = len > max ? len - max : 0;
  while (from < len && ((unsigned char)s[from] & 0xC0) == 0x80) from++;
  return from;
}

#endif
