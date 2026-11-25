/* Host helper for real-EPUB validation (tools/validate_real_epubs.py).
 *   pbr_cli spine <epub>   -> open status, then one line per spine item
 *   pbr_cli before <epub>  -> reads one position per stdin line, prints
 *                             status \t bytes \t crc32 of the text with ASCII
 *                             whitespace removed (trim_partial_word OFF) */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "../../src/epub/pbr_epub.h"
#include "../../third_party/miniz/miniz.h"

int main(int argc, char **argv)
{
  PbrEpub *e = NULL;
  PbrStatus st;
  char line[4096];

  if (argc != 3) {
    fprintf(stderr, "usage: pbr_cli spine|before <epub>\n");
    return 2;
  }
  st = pbr_epub_open(argv[2], &e);
  if (st != PBR_OK) {
    printf("OPEN\t%s\n", pbr_status_string(st));
    return 1;
  }
  if (strcmp(argv[1], "spine") == 0) {
    size_t i;
    printf("OPEN\tok\t%s\n", pbr_epub_opf_path(e));
    for (i = 0; i < pbr_epub_spine_count(e); i++)
      printf("%zu\t%d\t%s\n", i, pbr_epub_spine_linear(e, i), pbr_epub_spine_href(e, i));
  } else {
    PbrExtractOptions o = pbr_extract_options_default();
    o.trim_partial_word = 0;
    while (fgets(line, sizeof(line), stdin)) {
      PbrExtractResult r;
      size_t n = strlen(line);
      while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
      st = pbr_epub_text_before(e, line, &o, &r);
      if (st != PBR_OK) {
        printf("%s\t0\t0\n", pbr_status_string(st));
      } else {
        mz_ulong h = MZ_CRC32_INIT;
        size_t k, cnt = 0;
        for (k = 0; k < r.length; k++) {
          unsigned char c = (unsigned char)r.text[k];
          if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') continue;
          h = mz_crc32(h, &c, 1);
          cnt++;
        }
        printf("ok\t%zu\t%lu\n", cnt, (unsigned long)h);
        pbr_extract_result_free(&r);
      }
    }
  }
  pbr_epub_close(e);
  return 0;
}
