#include "app/pbr_recap_job.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The stage is the only field shared between threads while the job runs. */
static void set_stage(PbrRecapJob *j, PbrJobStage s)
{
  __atomic_store_n(&j->stage, (int)s, __ATOMIC_SEQ_CST);
}

PbrJobStage pbr_recap_job_stage(const PbrRecapJob *j)
{
  return (PbrJobStage)__atomic_load_n(&j->stage, __ATOMIC_SEQ_CST);
}

void pbr_recap_job_mark_started(PbrRecapJob *j)
{
  set_stage(j, PBR_JOB_CHECKING);
}

void pbr_recap_job_cancel(PbrRecapJob *j)
{
  __atomic_store_n(&j->cancel, 1, __ATOMIC_SEQ_CST);
}

int pbr_recap_job_cancelled(const PbrRecapJob *j)
{
  return pbr_ai_cancel_requested(&j->cancel);
}

static void free_ai_result(PbrRecapJob *j)
{
  pbr_ai_result_free(&j->ai);
  memset(&j->ai, 0, sizeof j->ai);
}

void pbr_recap_job_reset(PbrRecapJob *j)
{
  free_ai_result(j);
  memset(&j->report, 0, sizeof j->report);
  j->failure = PBR_JOB_FAIL_NONE;
  j->read_error[0] = 0;
  j->recap[0] = 0;
  __atomic_store_n(&j->cancel, 0, __ATOMIC_SEQ_CST);
  set_stage(j, PBR_JOB_IDLE);
}

/* Once cancelled, any failure is the cancellation: nothing to show the user. */
static int fail(PbrRecapJob *j, PbrJobFailure f)
{
  j->failure = pbr_recap_job_cancelled(j) ? PBR_JOB_FAIL_CANCELLED : f;
  set_stage(j, PBR_JOB_FAILED);
  return 0;
}

/* 1 when the earlier recap can be updated with the text read since its
 * position: *from is where that text starts in `text`. */
static int can_update(const PbrRecapJob *j, size_t earlier_len, const char *text, size_t len, size_t *from)
{
  return pbr_ai_recap_body_len(j->earlier_recap, earlier_len) > 0 &&
         pbr_recap_session_text_since(&j->session, j->earlier_position, text, len, from) &&
         len - *from <= j->cfg.max_chars; /* else a full recap of the final part says more */
}

int pbr_recap_job_run(PbrRecapJob *j)
{
  char *text = NULL;
  size_t len = 0, from = 0;
  const size_t earlier_len = strlen(j->earlier_recap);
  int update;

  j->transport.cancel = &j->cancel; /* the AI layer stops between attempts too */
  set_stage(j, PBR_JOB_CHECKING);
  if (!pbr_recap_session_refresh_book(&j->session, &j->book, &j->report)) return fail(j, PBR_JOB_FAIL_POSITION);
  if (pbr_recap_job_cancelled(j)) return fail(j, PBR_JOB_FAIL_CANCELLED);

  set_stage(j, PBR_JOB_PREPARING);
  if (!pbr_recap_session_read_text(&j->session, &text, &len, j->read_error, sizeof j->read_error))
    return fail(j, PBR_JOB_FAIL_READ);
  if (pbr_recap_job_cancelled(j)) {
    free(text);
    return fail(j, PBR_JOB_FAIL_CANCELLED);
  }
  update = can_update(j, earlier_len, text, len, &from);

  set_stage(j, PBR_JOB_SENDING);
  if (update)
    pbr_ai_generate_update(&j->cfg, &j->transport, j->earlier_recap, earlier_len, text + from, len - from,
                           &j->ai);
  else
    pbr_ai_generate_recap(&j->cfg, &j->transport, text, len, &j->ai);
  free(text); /* the book text never outlives the request */
  if (j->ai.status != PBR_AI_OK) return fail(j, PBR_JOB_FAIL_AI);
  /* The answer came in just after the user cancelled: dropped, as asked
   * (j->ai stays for the log: status and tokens). */
  if (pbr_recap_job_cancelled(j)) return fail(j, PBR_JOB_FAIL_CANCELLED);

  pbr_ai_format_recap(&j->ai, j->recap, sizeof j->recap);
  set_stage(j, PBR_JOB_DONE);
  return 1;
}

void pbr_recap_job_clear(PbrRecapJob *j)
{
  free_ai_result(j);
  memset(j->cfg.api_key, 0, sizeof j->cfg.api_key);
  set_stage(j, PBR_JOB_IDLE);
}
