/* Command-line probe: opens an EPUB, resolves one position and prints the tail
 * of the text before it, with timings and memory. No InkView. Read-only.
 *   epub_probe <book.epub> "<pbr:/webkit?##epubcfi(...)>" [tail_bytes] */
#include <stdio.h>
#include <stdlib.h>

#include "tools/probe_core.h"

int main(int argc, char **argv)
{
  PbrProbeReport rep;
  size_t tail = 200;

  if (argc < 3) {
    fprintf(stderr, "usage: %s <book.epub> <position> [tail_bytes]\n", argv[0]);
    return 2;
  }
  if (argc > 3) tail = (size_t)strtoul(argv[3], NULL, 10);
  return pbr_probe_run(argv[1], argv[2], tail, stdout, &rep);
}
