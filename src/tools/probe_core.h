#ifndef PBR_PROBE_CORE_H
#define PBR_PROBE_CORE_H

#include <stddef.h>
#include <stdio.h>

/* Read-only EPUB probe behind the epub_probe CLI (host smoke test and
 * manual checks of real EPUBs). No InkView. Never writes to the EPUB,
 * explorer-3.db or any system file. */

typedef struct {
  int ok;                 /* 1 only if open, resolve and extract all succeeded */
  char stage[16];         /* "open", "resolve", "extract" or "done" */
  char status[64];        /* status string of the failing/last stage */
  char href[512];         /* identified XHTML (inside the ZIP) */
  size_t spine_index, spine_count;
  size_t text_bytes, documents_read;
  double open_ms, resolve_ms, extract_ms, total_ms; /* wall clock */
  double cpu_ms;                                    /* user+sys */
  long rss_before_kb, rss_after_kb, hwm_kb;         /* -1 if /proc unavailable */
  char summary[2048];     /* short human text for a screen */
} PbrProbeReport;

/* Runs the probe; writes the full report to `log` (may be NULL).
 * `tail_bytes` = how many trailing bytes of the extracted text to print. */
int pbr_probe_run(const char *epub, const char *position, size_t tail_bytes, FILE *log,
                  PbrProbeReport *rep);

#endif
