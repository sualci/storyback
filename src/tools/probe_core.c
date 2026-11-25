#include "tools/probe_core.h"

#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#include "common/pbr_clock.h"
#include "common/pbr_utf8.h"
#include "epub/pbr_epub.h"

#define SUMMARY_TAIL_BYTES 700 /* what fits in PbrProbeReport.summary */

static double cpu_ms(void)
{
  struct rusage ru;
  if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
  return (double)(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000.0 +
         (double)(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000.0;
}

/* Reads a "Key:  N kB" line from /proc/self/status. */
static long proc_kb(const char *key)
{
  char line[256];
  size_t n = strlen(key);
  long v = -1;
  FILE *f = fopen("/proc/self/status", "r");
  if (!f) return -1;
  while (fgets(line, sizeof line, f)) {
    if (strncmp(line, key, n) == 0 && line[n] == ':') {
      v = strtol(line + n + 1, NULL, 10);
      break;
    }
  }
  fclose(f);
  return v;
}

static void fail(PbrProbeReport *rep, const char *stage, PbrStatus st, FILE *log)
{
  rep->ok = 0;
  snprintf(rep->stage, sizeof rep->stage, "%s", stage);
  snprintf(rep->status, sizeof rep->status, "%s", pbr_status_string(st));
  if (log) fprintf(log, "%s: ERROR %s\n", stage, rep->status);
}

static void finish(PbrProbeReport *rep, double t0, double c0)
{
  rep->total_ms = pbr_now_ms() - t0;
  rep->cpu_ms = cpu_ms() - c0;
  rep->rss_after_kb = proc_kb("VmRSS");
  rep->hwm_kb = proc_kb("VmHWM");
}

static void make_summary(PbrProbeReport *rep, const char *tail)
{
  snprintf(rep->summary, sizeof rep->summary,
           "%s (%s)\nXHTML: %s\nspine %lu/%lu, %lu docs, %lu bytes\n"
           "time: %.0f ms (open %.0f, resolve %.0f, extract %.0f), CPU %.0f ms\n"
           "memory KB: before %ld, after %ld, peak %ld\n\n%s",
           rep->ok ? "OK" : "ERROR", rep->ok ? rep->stage : rep->status, rep->href,
           (unsigned long)rep->spine_index, (unsigned long)rep->spine_count,
           (unsigned long)rep->documents_read, (unsigned long)rep->text_bytes, rep->total_ms,
           rep->open_ms, rep->resolve_ms, rep->extract_ms, rep->cpu_ms, rep->rss_before_kb,
           rep->rss_after_kb, rep->hwm_kb, tail ? tail : "");
}

int pbr_probe_run(const char *epub, const char *position, size_t tail_bytes, FILE *log,
                  PbrProbeReport *rep)
{
  PbrEpub *e = NULL;
  PbrResolved r;
  PbrExtractOptions o = pbr_extract_options_default();
  PbrExtractResult x;
  PbrStatus st;
  double t0, t1, c0;

  memset(rep, 0, sizeof *rep);
  rep->rss_before_kb = proc_kb("VmRSS");
  t0 = pbr_now_ms();
  c0 = cpu_ms();
  if (log) fprintf(log, "epub: %s\nposition: %s\n", epub, position);

  st = pbr_epub_open(epub, &e);
  t1 = pbr_now_ms();
  rep->open_ms = t1 - t0;
  if (log) fprintf(log, "open: %s (%.1f ms)\n", pbr_status_string(st), rep->open_ms);
  if (st != PBR_OK) {
    fail(rep, "open", st, log);
    finish(rep, t0, c0);
    make_summary(rep, NULL);
    return 1;
  }
  rep->spine_count = pbr_epub_spine_count(e);
  if (log) fprintf(log, "opf: %s, spine items: %lu\n", pbr_epub_opf_path(e), (unsigned long)rep->spine_count);

  st = pbr_epub_resolve(e, position, &r);
  rep->resolve_ms = pbr_now_ms() - t1;
  if (log) fprintf(log, "resolve: %s (%.1f ms)\n", pbr_status_string(st), rep->resolve_ms);
  if (st != PBR_OK) {
    fail(rep, "resolve", st, log);
    pbr_epub_close(e);
    finish(rep, t0, c0);
    make_summary(rep, NULL);
    return 1;
  }
  rep->spine_index = r.spine_index;
  snprintf(rep->href, sizeof rep->href, "%s", r.href);
  if (log)
    fprintf(log, "xhtml: %s\nspine[%lu] precision=%d element_id='%s' offset=%lu/%lu\n", r.href,
            (unsigned long)r.spine_index, (int)r.precision, r.element_id, r.text_offset,
            r.chunk_length);

  t1 = pbr_now_ms();
  st = pbr_epub_text_before(e, position, &o, &x);
  rep->extract_ms = pbr_now_ms() - t1; /* includes its own internal resolve */
  if (log) fprintf(log, "extract: %s (%.1f ms)\n", pbr_status_string(st), rep->extract_ms);
  if (st != PBR_OK) {
    fail(rep, "extract", st, log);
    pbr_epub_close(e);
    finish(rep, t0, c0);
    make_summary(rep, NULL);
    return 1;
  }

  rep->ok = 1;
  snprintf(rep->stage, sizeof rep->stage, "done");
  snprintf(rep->status, sizeof rep->status, "%s", pbr_status_string(st));
  rep->text_bytes = x.length;
  rep->documents_read = x.documents_read;
  {
    size_t from = pbr_utf8_tail_start(x.text, x.length, tail_bytes);
    if (log)
      fprintf(log, "text bytes: %lu, documents read: %lu\n--- last %lu bytes ---\n%s\n--- end ---\n",
              (unsigned long)x.length, (unsigned long)x.documents_read,
              (unsigned long)(x.length - from), x.text + from);
    finish(rep, t0, c0);
    make_summary(rep, x.text + pbr_utf8_tail_start(x.text, x.length, SUMMARY_TAIL_BYTES));
  }
  pbr_extract_result_free(&x);
  pbr_epub_close(e);
  if (log)
    fprintf(log, "total: %.1f ms wall, %.1f ms CPU; VmRSS before/after %ld/%ld KB, VmHWM %ld KB\n",
            rep->total_ms, rep->cpu_ms, rep->rss_before_kb, rep->rss_after_kb, rep->hwm_kb);
  return 0;
}
