/* PC/CLI front-end of the position -> text pipeline: reads the current book and its
 * CFI from an explorer-3.db (or a copy taken from the device) and prints the
 * same report the device app writes to recap.log, plus the end of the text
 * read (never in the device log), to check where the text stops.
 * Read-only on the database.
 *   recap_probe <explorer-3.db> [tmp_dir]
 * Note: EPUB paths stored in the database are device paths (/mnt/ext1/...),
 * so on a PC this only finds the EPUB if that path exists locally. */
#include <stdio.h>
#include <stdlib.h>

#include "app/pbr_recap_session.h"
#include "common/pbr_utf8.h"

#define TAIL_BYTES 700

int main(int argc, char **argv)
{
  PbrRecapSession s;
  PbrRecapReport r;
  static char out[8192];
  char err[200], *text = NULL;
  size_t len = 0;
  int ok;

  if (argc < 2) {
    fprintf(stderr, "usage: %s <explorer-3.db> [tmp_dir]\n", argv[0]);
    return 2;
  }
  pbr_recap_session_init(&s);
  ok = pbr_recap_session_refresh(&s, argv[1], argc > 2 ? argv[2] : NULL, &r);
  pbr_recap_format(&r, out, sizeof out);
  fputs(out, stdout);
  if (ok && pbr_recap_session_read_text(&s, &text, &len, err, sizeof err))
    printf("\nEnd of the text read:\n%s\n", text + pbr_utf8_tail_start(text, len, TAIL_BYTES));
  free(text);
  return ok ? 0 : 1;
}
