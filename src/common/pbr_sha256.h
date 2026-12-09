#ifndef PBR_SHA256_H
#define PBR_SHA256_H

#include <stddef.h>
#include <stdint.h>

/* SHA-256 (FIPS 180-4), no external dependency. Used to check a downloaded
 * update against the checksum published with the release. */

#define PBR_SHA256_SIZE 32

typedef struct {
  uint32_t h[8];
  uint64_t bytes;          /* total length so far */
  unsigned char block[64];
  size_t used;             /* bytes waiting in block */
} PbrSha256;

void pbr_sha256_init(PbrSha256 *c);
void pbr_sha256_update(PbrSha256 *c, const void *data, size_t n);
void pbr_sha256_final(PbrSha256 *c, unsigned char out[PBR_SHA256_SIZE]);

/* Lowercase hex, NUL-terminated (65 bytes). */
void pbr_sha256_hex(const unsigned char d[PBR_SHA256_SIZE], char out[2 * PBR_SHA256_SIZE + 1]);

/* Hashes a whole file. Returns 1 and fills out (and *size, if given), 0 when
 * the file cannot be read. */
int pbr_sha256_file(const char *path, unsigned char out[PBR_SHA256_SIZE], unsigned long *size);

#endif
