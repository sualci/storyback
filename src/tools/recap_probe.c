/* PC/CLI front-end of the Phase 4 pipeline: reads the current book and its
 * CFI from an explorer-3.db (or a copy taken from the device) and prints the
 * same report the device app shows. Read-only on the database.
 *   recap_probe <explorer-3.db> [tmp_dir]
 * Note: EPUB paths stored in the database are device paths (/mnt/ext1/...),
 * so on a PC this only finds the EPUB if that path exists locally. */
#include <stdio.h>

#include "app/pbr_recap_session.h"

int main(int argc, char **argv)
{
  PbrRecapSession s;
  PbrRecapReport r;
  static char out[8192];
  int ok;

  if (argc < 2) {
    fprintf(stderr, "usage: %s <explorer-3.db> [tmp_dir]\n", argv[0]);
    return 2;
  }
  pbr_recap_session_init(&s);
  ok = pbr_recap_session_refresh(&s, argv[1], argc > 2 ? argv[2] : NULL, &r);
  pbr_recap_format(&r, out, sizeof out);
  fputs(out, stdout);
  return ok ? 0 : 1;
}
