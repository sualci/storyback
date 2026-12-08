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
  set_stage(j, PBR_JOB_IDLE);
}

static int fail(PbrRecapJob *j, PbrJobFailure f)
{
  j->failure = f;
  set_stage(j, PBR_JOB_FAILED);
  return 0;
}

int pbr_recap_job_run(PbrRecapJob *j)
{
  char *text = NULL;
  size_t len = 0;

  set_stage(j, PBR_JOB_CHECKING);
  if (!pbr_recap_session_refresh_book(&j->session, &j->book, &j->report)) return fail(j, PBR_JOB_FAIL_POSITION);

  set_stage(j, PBR_JOB_PREPARING);
  if (!pbr_recap_session_read_text(&j->session, &text, &len, j->read_error, sizeof j->read_error))
    return fail(j, PBR_JOB_FAIL_READ);

  set_stage(j, PBR_JOB_SENDING);
  pbr_ai_generate_recap(&j->cfg, &j->transport, text, len, &j->ai);
  free(text); /* the book text never outlives the request */
  if (j->ai.status != PBR_AI_OK) return fail(j, PBR_JOB_FAIL_AI);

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
