#ifndef PBR_RECAP_JOB_H
#define PBR_RECAP_JOB_H

#include "ai/pbr_ai.h"
#include "app/pbr_recap_session.h"

/* One recap request, from the verified position to the formatted recap:
 *   check the position -> extract the text read so far -> ask the AI.
 * No InkView, no threads and no network of its own (the transport is
 * injected), so it runs the same in a worker thread on the reader and
 * synchronously in the PC tests. The Wi-Fi connection, consent, saving the
 * recap and every message on screen stay with the caller.
 *
 * Threading contract: the caller fills the inputs, then runs
 * pbr_recap_job_run() (typically in a worker thread) and does not touch the
 * job until pbr_recap_job_stage() reports DONE or FAILED, except for reading
 * the stage, which is safe from any thread, and reading `book`, which the job
 * only reads. */

typedef enum {
  PBR_JOB_IDLE = 0,
  PBR_JOB_CHECKING,  /* verifying the position against the EPUB */
  PBR_JOB_PREPARING, /* extracting the text read so far */
  PBR_JOB_SENDING,   /* waiting for the AI service */
  PBR_JOB_DONE,      /* the recap is in `recap` */
  PBR_JOB_FAILED     /* see `failure` */
} PbrJobStage;

typedef enum {
  PBR_JOB_FAIL_NONE = 0,
  PBR_JOB_FAIL_POSITION, /* report.ok == 0: see report.error, pbr_recap_error_hint() */
  PBR_JOB_FAIL_READ,     /* text extraction failed: see read_error */
  PBR_JOB_FAIL_AI        /* the AI request failed: see ai.status / ai.message */
} PbrJobFailure;

typedef struct {
  /* inputs */
  PbrBookPosition book;      /* copy of the book as listed when the recap was asked for */
  PbrAiConfig cfg;           /* wiped by pbr_recap_job_clear() */
  PbrAiTransport transport;
  PbrRecapSession session;   /* the caller's verified-position cache; updated by the job */
  /* Optional: the recap saved for an earlier position of this book and EPUB
   * file (pbr_recap_store_load_latest with info.current == 0) and that
   * position. When the text read up to it is verified to be an exact prefix
   * of the text read now, and the new part fits in cfg.max_chars, the AI
   * updates that recap with the new text only; otherwise (or when empty) a
   * full recap is made. */
  char earlier_recap[16384];
  char earlier_position[1024];

  /* outputs */
  int stage;                 /* PbrJobStage; read it with pbr_recap_job_stage() */
  PbrJobFailure failure;
  PbrRecapReport report;     /* position check, as from pbr_recap_session_refresh_book() */
  PbrAiResult ai;            /* AI result (status, sizes, tokens, ai.incremental); freed by pbr_recap_job_clear() */
  char read_error[300];
  char recap[16384];         /* pbr_ai_format_recap() text when DONE */
} PbrRecapJob;

/* Resets the outputs (stage IDLE). The inputs are left as they are. */
void pbr_recap_job_reset(PbrRecapJob *j);

/* Runs every step synchronously; returns 1 when DONE, 0 when FAILED. */
int pbr_recap_job_run(PbrRecapJob *j);

PbrJobStage pbr_recap_job_stage(const PbrRecapJob *j);

/* Marks a job as started (CHECKING) before its thread runs, so that it reads
 * as running at once. */
void pbr_recap_job_mark_started(PbrRecapJob *j);

/* Frees the AI result and wipes the API key. Stage back to IDLE. */
void pbr_recap_job_clear(PbrRecapJob *j);

#endif
