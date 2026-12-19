/* StoryBack UI actions: recap creation (AI settings check, consent, Wi-Fi,
 * then position check, text and request in a worker thread), the on-device
 * logs and the launcher entry. Drawing is left to the views (recap_book.c,
 * recap_list.c). */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ai/pbr_ai.h"
#include "ai/pbr_http_curl.h"
#include "app/pbr_launcher.h"
#include "app/pbr_recap_store.h"
#include "common/pbr_version.h"
#include "ui/inkview/recap_internal.h"
#include "config_example.h" /* generated from tools/config.example.txt */
#include "ui/inkview/storyback_icons.h"

/* ---------- files and logs ---------- */

int recap_ensure_data_dir(void)
{
    /* /mnt/ext1/system exists on every PocketBook; only our folder is created. */
    return mkdir(RECAP_DATA_DIR, 0755) == 0 || errno == EEXIST;
}

void recap_migrate_legacy_data(void)
{
    struct stat sb;
    if (stat(RECAP_DATA_DIR, &sb) == 0) return; /* already migrated or fresh install */
    if (stat(RECAP_LEGACY_DATA_DIR, &sb) != 0 || !S_ISDIR(sb.st_mode)) return;
    /* Same filesystem: an atomic move. On failure the app simply starts with an
     * empty folder and the old one stays untouched. */
    rename(RECAP_LEGACY_DATA_DIR, RECAP_DATA_DIR);
}

FILE *recap_open_data_file(const char *path, const char *mode)
{
    return recap_ensure_data_dir() ? fopen(path, mode) : NULL;
}

void recap_now_string(char *buf, size_t n)
{
    time_t now = time(NULL);
    buf[0] = 0;
    strftime(buf, n, "%Y-%m-%d %H:%M:%S", localtime(&now));
}

/* Report of the last position check (pbr_recap_format). Never contains the API
 * key or any book text. */
static void write_log(const recap_screen *s, int saved)
{
    char when[32];
    FILE *f = recap_open_data_file(RECAP_LOG_FILE, "w");
    if (!f) return;
    recap_now_string(when, sizeof when);
    fprintf(f, "%s %s\nDate: %s\nFirmware DB: %s (read-only, copied to %s)\n", STORYBACK_NAME,
            STORYBACK_VERSION, when, RECAP_FIRMWARE_DB, RECAP_TMP_DIR);
    if (s->report.have_book)
        fprintf(f, "book_id=%ld profile=%ld cpage=%ld npage=%ld opentime=%lld position_ts=%lld "
                   "epub_candidates=%d epub_readable=%d\n",
                s->report.book.book_id, s->report.book.profile_id, s->report.book.cpage,
                s->report.book.npage, s->report.book.opentime, s->report.book.position_ts,
                s->report.book.epub_candidates, s->report.book.epub_readable);
    if (s->report.ok && s->report.have_resolved)
        fprintf(f, "spine_index=%lu idref=%s element_id=%s precision=%d offset=%lu/%lu\n",
                (unsigned long)s->report.resolved.spine_index, s->report.resolved.idref,
                s->report.resolved.element_id, (int)s->report.resolved.precision,
                s->report.resolved.text_offset, s->report.resolved.chunk_length);
    fprintf(f, "cache: %s%s\n\n", s->report.from_cache ? "reused" : "not used", saved ? ", saved" : "");
    fputs(s->text, f);
    fclose(f);
}

/* Metadata only: the key is masked and no book text is ever written. */
static void write_ai_log(const PbrAiConfig *cfg, const PbrCurlCtx *cc, const char *phase,
                         const PbrAiResult *r, const char *extra)
{
    char when[32], masked[64], host[128];
    FILE *f = recap_open_data_file(RECAP_AI_LOG_FILE, "a");
    if (!f) return;
    recap_now_string(when, sizeof when);
    pbr_ai_mask_key(cfg->api_key, masked, sizeof masked);
    pbr_ai_endpoint_host(cfg, host, sizeof host);
    fprintf(f, "[%s] %s\n  provider=%s host=%s model=%s key=%s timeout=%lds max_attempts=%d max_chars=%lu\n"
               "  ca_file=%s curl=%s\n",
            when, phase, cfg->provider == PBR_AI_PROVIDER_OPENAI ? "openai" : "gemini", host,
            cfg->model[0] ? cfg->model : "(none)", masked, cfg->timeout_s, cfg->max_attempts,
            (unsigned long)cfg->max_chars, cfg->ca_file[0] ? cfg->ca_file : "(default)",
            cc->curl_version[0] ? cc->curl_version : "?");
    if (r)
        fprintf(f, "  status=%s mode=%s http=%ld attempts=%d sent=%lu bytes%s tokens=%ld/%ld\n  detail=%s\n",
                pbr_ai_status_string(r->status), r->incremental ? "update" : "full", r->http_status, r->attempts,
                (unsigned long)r->sent_bytes, r->sent_truncated ? " (final part only)" : "",
                r->prompt_tokens, r->output_tokens, r->message[0] ? r->message : "-");
    if (extra) fprintf(f, "  %s\n", extra);
    fclose(f);
}

/* ---------- launcher entry ---------- */

/* Width of the firmware's own app icons in the current theme, which depends on
 * the screen resolution; 0 if the theme has none of these. The bitmap is only
 * measured, never drawn or copied. */
static int theme_app_icon_size(void)
{
    static const char *const names[] = {"desktop_app_library", "desktop_app_settings", "desktop_app_unknown"};
    size_t i;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        const ibitmap *b = IsResourcePresent(names[i]) ? GetResource(names[i], NULL) : NULL;
        if (b && b->width > 0) return b->width;
    }
    return 0;
}

/* The embedded icon pair closest in size to `want` pixels. */
static const storyback_icon_set *closest_icons(int want)
{
    const size_t count = sizeof storyback_icon_sets / sizeof storyback_icon_sets[0];
    size_t i, best = 0;
    for (i = 1; i < count; i++)
        if (abs(storyback_icon_sets[i].size - want) < abs(storyback_icon_sets[best].size - want)) best = i;
    return &storyback_icon_sets[best];
}

/* The launcher icons in the size of the theme's app icons, so our name sits on
 * the same line as the other apps' names on every model. */
static const storyback_icon_set *launcher_icons(void)
{
    const int theme = theme_app_icon_size();
    return closest_icons(theme > 0 ? theme : STORYBACK_ICON_DEFAULT_SIZE);
}

/* /proc/self/exe as the kernel reports it; 0 if unknown. */
static int read_self_exe(char *out, size_t size)
{
    ssize_t n = readlink("/proc/self/exe", out, size - 1);
    if (n <= 0 || (size_t)n >= size - 1) return 0;
    out[n] = 0;
    return 1;
}

static void strip_suffix(char *s, const char *suffix)
{
    size_t len = strlen(s), k = strlen(suffix);
    if (len > k && strcmp(s + len - k, suffix) == 0) s[len - k] = 0;
}

void recap_self_path(char *out, size_t size)
{
    if (!read_self_exe(out, size)) {
        snprintf(out, size, "%s", RECAP_APP_PATH);
        return;
    }
    /* After the file was replaced (an update), the kernel marks the old one. */
    strip_suffix(out, " (deleted)");
}

void recap_register_launcher(void)
{
    char self[512];
    const storyback_icon_set *icons = launcher_icons();
    PbrLauncherEntry e;
    PbrLauncherStatus st = PBR_LAUNCHER_ERROR;
    int icons_ok;
    FILE *f;

    /* The entry must point at this very binary, wherever it was copied. */
    recap_self_path(self, sizeof self);
    e.id = RECAP_APP_ID;
    e.app_path = self;
    e.title = STORYBACK_NAME;
    e.icon = RECAP_ICON_REL;
    e.focused_icon = RECAP_ICON_FOCUSED_REL;

    /* Icons first: the menu entry never points at a missing file. */
    icons_ok = (mkdir(RECAP_ICON_DIR, 0755) == 0 || errno == EEXIST) &&
               pbr_launcher_write_file_if_changed("/mnt/ext1/" RECAP_ICON_REL, icons->normal,
                                                  icons->normal_len) &&
               pbr_launcher_write_file_if_changed("/mnt/ext1/" RECAP_ICON_FOCUSED_REL, icons->focused,
                                                  icons->focused_len);
    if (icons_ok) st = pbr_launcher_register(RECAP_LAUNCHER_CONFIG, RECAP_LAUNCHER_BACKUP, &e);

    if ((f = recap_open_data_file(RECAP_LAUNCHER_LOG, "w")) != NULL) {
        fprintf(f, "app=%s\nicons=%s (%d px; theme app icons: %d px)\nview.json: %s\n", self,
                icons_ok ? "ok" : "FAILED", icons->size, theme_app_icon_size(),
                icons_ok ? pbr_launcher_status_string(st) : "skipped");
        fclose(f);
    }
}

static unsigned long le32(const unsigned char *p)
{
    return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

/* Decodes the 8-bit indexed, bottom-up BMP written by tools/make_icon.py. */
ibitmap *recap_app_logo(int size)
{
    const storyback_icon_set *icons = closest_icons(size);
    const unsigned char *b = icons->normal;
    const size_t n = icons->normal_len;
    unsigned char grey[256];
    unsigned long off, info, colors, w, h, stride, x, y;
    ibitmap *bm;

    if (n < 54 || b[0] != 'B' || b[1] != 'M' || (b[28] | b[29] << 8) != 8 || le32(b + 30) != 0) return NULL;
    off = le32(b + 10);
    info = le32(b + 14);
    w = le32(b + 18);
    h = le32(b + 22); /* a top-down BMP has a negative height: rejected by the limit below */
    colors = le32(b + 46);
    if (colors == 0 || colors > 256) colors = 256;
    if (w == 0 || h == 0 || w > 1024 || h > 1024) return NULL;
    stride = (w + 3) & ~3UL;
    if (14 + info + colors * 4 > n || off > n || stride * h > n - off) return NULL;
    memset(grey, 255, sizeof grey);
    for (x = 0; x < colors; x++) grey[x] = b[14 + info + x * 4 + 1]; /* green of B,G,R,0: grey palette */
    if ((bm = malloc(sizeof *bm + w * h)) == NULL) return NULL;
    bm->width = (unsigned short)w;
    bm->height = (unsigned short)h;
    bm->depth = 8;
    bm->scanline = (unsigned short)w;
    for (y = 0; y < h; y++) {
        const unsigned char *row = b + off + (h - 1 - y) * stride;
        for (x = 0; x < w; x++) bm->data[y * w + x] = grey[row[x]];
    }
    return bm;
}

/* ---------- BOOK screen state ---------- */

static void set_error(recap_screen *s, const char *title, const char *hint, const char *detail)
{
    snprintf(s->error_title, sizeof s->error_title, "%s", title);
    snprintf(s->error_hint, sizeof s->error_hint, "%s", hint);
    snprintf(s->error_detail, sizeof s->error_detail, "%s", detail ? detail : "");
    s->state = RECAP_ERROR;
}

static void show_recap(recap_screen *s, const PbrRecapStoreInfo *info)
{
    s->state = RECAP_READY;
    s->saved_info = *info;
    s->page = 0;
    recap_layout_prepare(s);
}

/* The recap of the current position, or else the one of an earlier position
 * (shown with an "Update recap" button). */
void recap_load_saved(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    PbrRecapStoreInfo info;
    if (!b) return;
    memset(&info, 0, sizeof info);
    if (pbr_recap_store_load_latest(RECAP_STORE_DIR, b, s->recap, sizeof s->recap, &info)) {
        s->saved[s->selected] = info.current;
        show_recap(s, &info);
    } else {
        s->saved[s->selected] = 0;
        s->state = RECAP_NONE;
    }
}

/* ---------- network ---------- */

static void sleep_ms(void *ctx, unsigned ms)
{
    struct timespec ts;
    (void)ctx;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* libcurl transport configured from the user's settings. */
static void make_transport(const PbrAiConfig *cfg, PbrCurlCtx *cc, PbrAiTransport *t)
{
    memset(cc, 0, sizeof *cc);
    cc->ca_file = cfg->ca_file;
    memset(t, 0, sizeof *t);
    t->http = pbr_http_curl;
    t->http_ctx = cc;
    t->sleep = sleep_ms;
}

/* Returns 1 when connected; otherwise fills err with the firmware's reason.
 * With `inline_status` the screen already says it is connecting (the recap
 * job's status); otherwise a busy screen does. NetConnect() blocks. */
static int connect_wifi(recap_screen *s, int inline_status, char *err, size_t n)
{
    int rc;
    const char *e;
    if (QueryNetwork() & NET_CONNECTED) return 1;
    if (inline_status) recap_redraw(s, 0);
    else recap_busy(s, pbr_tr(PBR_S_BUSY_WIFI));
    rc = NetConnect(NULL);
    if (rc == NET_OK) return 1;
    e = NetError(rc);
    snprintf(err, n, pbr_tr(PBR_S_WIFI_ERROR), rc, e ? ": " : "", e ? e : "");
    return 0;
}

/* The "Wi-Fi did not connect" dialog, with the firmware's reason. */
static void show_wifi_error(recap_screen *s, const char *err)
{
    static char msg[500]; /* Dialog() keeps the pointer */
    snprintf(msg, sizeof msg, "%s\n\n%s", pbr_tr(PBR_S_WIFI_HINT), err);
    recap_finish(s);
    recap_dialog(s, ICON_WARNING, pbr_tr(PBR_S_WIFI_TITLE), msg, "OK", NULL, NULL);
}

int recap_connect_wifi(recap_screen *s)
{
    char err[200];
    if (connect_wifi(s, 0, err, sizeof err)) return 1;
    show_wifi_error(s, err);
    return 0;
}

/* ---------- the recap job: worker thread + timer ----------
 * Only the worker runs pbr_recap_job_run() (position check, text, AI
 * request; no InkView). Everything else happens here on the main thread:
 * Wi-Fi, logs, saving, and every repaint, driven by a timer that polls the
 * job's stage once a second. */

#define JOB_TIMER "storyback_recap_job"
#define JOB_POLL_MS 1000

static recap_screen *g_job_screen; /* timer callbacks carry no context */
static pthread_t g_job_thread;

static void *job_thread(void *arg)
{
    pbr_recap_job_run((PbrRecapJob *)arg);
    return NULL;
}

int recap_job_for(const recap_screen *s, long book_id)
{
    return s->job_active && s->job.book.book_id == book_id;
}

const char *recap_job_status(const recap_screen *s)
{
    if (!s->job_active) return NULL;
    if (pbr_recap_job_cancelled(&s->job)) return pbr_tr(PBR_S_JOB_CANCELLING);
    switch (pbr_recap_job_stage(&s->job)) {
        case PBR_JOB_IDLE: return pbr_tr(PBR_S_BUSY_WIFI); /* the worker starts once connected */
        case PBR_JOB_CHECKING: return pbr_tr(PBR_S_BUSY_CHECK_POS);
        case PBR_JOB_PREPARING: return pbr_tr(PBR_S_BUSY_PREPARE);
        default: return pbr_tr(PBR_S_BUSY_CREATING);
    }
}

/* The job's book is on screen (its BOOK view). */
static int job_on_screen(const recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    return s->view == VIEW_BOOK && b && b->book_id == s->job.book.book_id;
}

int recap_job_cancellable(const recap_screen *s)
{
    const PbrJobStage st = s->job_active ? pbr_recap_job_stage(&s->job) : PBR_JOB_IDLE;
    /* IDLE: Wi-Fi still connecting on this thread; DONE / FAILED: already over. */
    return (st == PBR_JOB_CHECKING || st == PBR_JOB_PREPARING || st == PBR_JOB_SENDING) &&
           !pbr_recap_job_cancelled(&s->job);
}

/* The worker sees the flag between steps and libcurl within about a second;
 * job_tick() then ends the job as usual. Meanwhile "Cancelling..." is shown. */
void recap_cancel(recap_screen *s)
{
    if (!recap_job_cancellable(s)) return;
    pbr_recap_job_cancel(&s->job);
    if (recap_screen_is_ours(s)) recap_redraw(s, 0);
}

/* Error title, hint and detail of a failed job. */
static void job_error(const PbrRecapJob *j, const char **title, const char **hint, char *detail, size_t n)
{
    detail[0] = 0;
    switch (j->failure) {
        case PBR_JOB_FAIL_POSITION:
            *title = pbr_tr(PBR_S_ERR_POSITION_TITLE);
            *hint = pbr_recap_error_hint(&j->report);
            snprintf(detail, n, "%s", j->report.error);
            return;
        case PBR_JOB_FAIL_READ:
            *title = pbr_tr(PBR_S_ERR_READ_TITLE);
            *hint = j->read_error;
            return;
        default:
            *title = pbr_tr(PBR_S_ERR_RECAP_TITLE);
            *hint = pbr_ai_status_hint(j->ai.status);
            if (j->ai.http_status)
                snprintf(detail, n, "%s (HTTP %ld): %s", pbr_ai_status_string(j->ai.status), j->ai.http_status,
                         j->ai.message);
            else
                snprintf(detail, n, "%s: %s", pbr_ai_status_string(j->ai.status), j->ai.message);
            return;
    }
}

/* Logs, cache and, on success, the saved recap. Returns 1 when it was saved. */
static int record_job_result(recap_screen *s, int ok)
{
    PbrRecapJob *j = &s->job;
    int saved_cache = 0, stored = 0;

    /* The position check of the job is now the last one (recap.log, cache). */
    s->session = j->session;
    s->report = j->report;
    if (j->report.ok && !j->report.from_cache && recap_ensure_data_dir())
        saved_cache = pbr_recap_session_save(&s->session, RECAP_CACHE_FILE);
    pbr_recap_format(&s->report, s->text, sizeof s->text);
    write_log(s, saved_cache);
    if (j->failure == PBR_JOB_FAIL_CANCELLED)
        /* With the AI result only once a request was sent. */
        write_ai_log(&j->cfg, &s->job_curl, "recap", j->ai.attempts > 0 ? &j->ai : NULL, "cancelled by the user");
    else if (j->failure != PBR_JOB_FAIL_POSITION)
        write_ai_log(&j->cfg, &s->job_curl, "recap", j->failure == PBR_JOB_FAIL_READ ? NULL : &j->ai,
                     j->failure == PBR_JOB_FAIL_READ ? j->read_error : NULL);
    if (ok) {
        /* Saved for the position it was made for, even if the list moved on. */
        stored = pbr_recap_store_save(RECAP_STORE_DIR, &j->book, j->session.file_size, j->session.file_mtime,
                                      j->recap);
        recap_refresh_saved_flags(s);
    }
    return stored;
}

/* The job's book is on screen: its page shows the result. */
static void show_job_result(recap_screen *s, int ok, int stored, const char *title, const char *hint,
                            const char *detail)
{
    const PbrRecapJob *j = &s->job;
    const PbrBookPosition *b = recap_selected_book(s);
    if (!ok) {
        set_error(s, title, hint, detail);
    } else if (stored) {
        recap_load_saved(s); /* current, or earlier if the list moved on meanwhile */
    } else if (strcmp(b->position, j->book.position) == 0) {
        /* Could not be saved: shown once, for this exact position only. */
        PbrRecapStoreInfo info;
        memset(&info, 0, sizeof info);
        snprintf(s->recap, sizeof s->recap, "%s", j->recap);
        info.created = (long long)time(NULL);
        info.current = 1;
        info.cpage = j->book.cpage;
        info.npage = j->book.npage;
        show_recap(s, &info);
    } else {
        s->state = RECAP_NONE;
    }
    /* A dialog or busy screen is in front: it repaints when it closes. */
    if (recap_screen_is_ours(s)) recap_redraw(s, 0);
}

/* Main thread, once the worker has ended: logs, cache, saved recap, and the
 * result on the book's page (when it is the view) and/or as a notice. With
 * the app behind something else the page is updated too, since it comes back
 * as it was if no book was read meanwhile; a notice tells the result either way. */
static void finish_job(recap_screen *s)
{
    PbrRecapJob *j = &s->job;
    const int ok = pbr_recap_job_stage(j) == PBR_JOB_DONE;
    const int on_page = job_on_screen(s);
    const int stored = record_job_result(s, ok);
    char detail[400];
    const char *title = NULL, *hint = NULL;

    if (!ok) job_error(j, &title, &hint, detail, sizeof detail);
    /* The job is over before anything is drawn ("Creating recap..." goes away). */
    s->job_active = 0;
    if (j->failure == PBR_JOB_FAIL_CANCELLED) {
        /* As asked: no error and no notice. The book shows what it showed
         * before (its earlier recap, or "Create recap"). */
        if (on_page) recap_load_saved(s);
        if (recap_screen_is_ours(s)) recap_redraw(s, 0);
    } else if (on_page && !s->in_background) {
        show_job_result(s, ok, stored, title, hint, detail);
    } else {
        char text[600];
        if (on_page) show_job_result(s, ok, stored, title, hint, detail); /* drawn once back in front */
        if (ok) snprintf(text, sizeof text, pbr_tr(PBR_S_JOB_READY_BODY), recap_book_title(&j->book));
        else snprintf(text, sizeof text, "%s\n\n%s", recap_book_title(&j->book), hint);
        /* Repaints (the list loses "Creating recap...") and then shows the notice,
         * or keeps it for when the screen is ours again. */
        recap_notice(s, ok ? ICON_INFORMATION : ICON_WARNING, ok ? pbr_tr(PBR_S_JOB_READY_TITLE) : title, text);
    }
    pbr_recap_job_clear(j); /* after the hint and the title, which may point into the job */
}

static void job_tick(void)
{
    recap_screen *s = g_job_screen;
    PbrJobStage st;
    if (!s || !s->job_active) return;
    st = pbr_recap_job_stage(&s->job);
    if (st == PBR_JOB_DONE || st == PBR_JOB_FAILED) {
        pthread_join(g_job_thread, NULL); /* already ended: returns at once */
        finish_job(s);
        return;
    }
    /* New step: only the job's own BOOK view shows it. */
    if ((int)st != s->job_shown_stage) {
        s->job_shown_stage = (int)st;
        if (job_on_screen(s) && s->state != RECAP_READY && recap_screen_is_ours(s)) recap_redraw(s, 0);
    }
    SetHardTimer(JOB_TIMER, job_tick, JOB_POLL_MS);
}

/* Connects to Wi-Fi (blocking, with the status in the BOOK view) and starts
 * the worker. Errors before it starts are shown in the BOOK view as before. */
static void start_recap(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    PbrRecapJob *j = &s->job;
    PbrRecapStoreInfo info;
    char err[300];

    if (!b || s->job_active) return;
    pbr_recap_job_reset(j);
    j->book = *b;
    /* A recap of an earlier position is updated with what was read since
     * (the job verifies it and falls back to a full recap otherwise). Read
     * again from the store: after a failed update the screen shows the error. */
    j->earlier_position[0] = 0;
    if (!pbr_recap_store_load_latest(RECAP_STORE_DIR, b, j->earlier_recap, sizeof j->earlier_recap, &info) ||
        info.current)
        j->earlier_recap[0] = 0;
    else
        snprintf(j->earlier_position, sizeof j->earlier_position, "%s", info.position);
    pbr_ai_config_load(&j->cfg, RECAP_CONFIG_FILE);
    make_transport(&j->cfg, &s->job_curl, &j->transport);
    s->job_curl.cancel = &j->cancel; /* Cancel stops the request under way, too */
    j->session = s->session;
    s->job_active = 1; /* the stage stays IDLE while Wi-Fi connects */

    if (!connect_wifi(s, 1, err, sizeof err)) {
        write_ai_log(&j->cfg, &s->job_curl, "recap", NULL, err);
        pbr_recap_job_clear(j);
        s->job_active = 0;
        set_error(s, pbr_tr(PBR_S_WIFI_TITLE), pbr_tr(PBR_S_WIFI_HINT), err);
        return;
    }
    pbr_recap_job_mark_started(j); /* busy from now on, before the thread runs */
    s->job_shown_stage = PBR_JOB_CHECKING;
    if (pthread_create(&g_job_thread, NULL, job_thread, j) != 0) {
        write_ai_log(&j->cfg, &s->job_curl, "recap", NULL, "could not start the worker thread");
        pbr_recap_job_clear(j);
        s->job_active = 0;
        set_error(s, pbr_tr(PBR_S_ERR_RECAP_TITLE), pbr_tr(PBR_S_HINT_NO_MEMORY), "pthread_create");
        return;
    }
    g_job_screen = s;
    SetHardTimer(JOB_TIMER, job_tick, JOB_POLL_MS);
}

/* ---------- AI settings (config.txt is edited outside the app) ---------- */

/* Writes the commented template to config.txt unless the file already exists. */
static void ensure_config_file(void)
{
    struct stat sb;
    FILE *f;
    if (stat(RECAP_CONFIG_FILE, &sb) == 0) return;
    if ((f = recap_open_data_file(RECAP_CONFIG_FILE, "wb")) != NULL) {
        fwrite(storyback_config_example, 1, sizeof storyback_config_example, f);
        fclose(f);
    }
}

/* Explains where the AI is configured (Menu > AI settings). */
void recap_show_ai_help(recap_screen *s)
{
    PbrAiConfig cfg;
    char host[128];
    static char msg[900]; /* Dialog() keeps the pointer */
    int n;

    ensure_config_file();
    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    pbr_ai_endpoint_host(&cfg, host, sizeof host);
    n = snprintf(msg, sizeof msg, pbr_tr(PBR_S_AI_HELP_BODY), STORYBACK_URL);
    if (pbr_ai_config_ready(&cfg))
        snprintf(msg + n, sizeof msg - (size_t)n, pbr_tr(PBR_S_AI_NOW), host,
                 cfg.model[0] ? cfg.model : pbr_tr(PBR_S_AI_NONE),
                 pbr_tr(cfg.api_key[0] ? PBR_S_AI_TOKEN_SET : PBR_S_AI_TOKEN_NONE));
    else
        snprintf(msg + n, sizeof msg - (size_t)n, "%s", pbr_tr(PBR_S_AI_NOW_NOT_SET));
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    recap_dialog(s, ICON_INFORMATION, pbr_tr(PBR_S_MENU_AI), msg, "OK", NULL, NULL);
}

/* ---------- "Create recap" ---------- */

/* The user agreed to send text to this host. Remembered per host, so changing
 * the service in config.txt asks again. The consent file of the Gemini-only
 * versions (free text) counts for Gemini's host. */
#define LEGACY_CONSENT "The user agreed to send the text read to Google Gemini."
#define GEMINI_HOST "generativelanguage.googleapis.com"

/* The configured AI host in `host`; 1 when config.txt is enough to try a
 * request. The key is wiped from memory before returning. */
static int configured_host(char *host, size_t n)
{
    PbrAiConfig cfg;
    int ready;
    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    ready = pbr_ai_config_ready(&cfg);
    pbr_ai_endpoint_host(&cfg, host, n);
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    return ready;
}

static int consent_given(const char *host)
{
    char buf[256];
    size_t n;
    FILE *f = fopen(RECAP_CONSENT_FILE, "rb");
    if (!f) return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    if (strncmp(buf, LEGACY_CONSENT, sizeof LEGACY_CONSENT - 1) == 0) return strcmp(host, GEMINI_HOST) == 0;
    buf[strcspn(buf, "\r\n")] = 0;
    return strcmp(buf, host) == 0;
}

static void consent_handler(recap_screen *s, int button)
{
    char host[128];
    FILE *f;
    if (button != 1) {
        recap_redraw(s, 0); /* back to the book, nothing sent */
        return;
    }
    configured_host(host, sizeof host);
    if ((f = recap_open_data_file(RECAP_CONSENT_FILE, "w")) != NULL) {
        fprintf(f, "%s\n", host);
        fclose(f);
    }
    start_recap(s);
    recap_finish(s);
}

void recap_create(recap_screen *s)
{
    char host[128];
    static char consent_text[800]; /* Dialog() keeps the pointer */
    static char busy_text[400];
    const PbrBookPosition *b = recap_selected_book(s);

    if (!b) return;
    if (s->job_active) {
        /* One recap at a time; this book's own job is already on screen. */
        if (!recap_job_for(s, b->book_id)) {
            snprintf(busy_text, sizeof busy_text, pbr_tr(PBR_S_JOB_BUSY_BODY), recap_book_title(&s->job.book));
            Message(ICON_INFORMATION, pbr_tr(PBR_S_JOB_BUSY_TITLE), busy_text, 3000);
        }
        return;
    }
    if (!configured_host(host, sizeof host)) {
        ensure_config_file();
        recap_dialog(s, ICON_WARNING, pbr_tr(PBR_S_NOAI_TITLE), pbr_tr(PBR_S_NOAI_BODY), "OK", NULL, NULL);
        return;
    }
    if (!consent_given(host)) {
        snprintf(consent_text, sizeof consent_text, pbr_tr(PBR_S_CONSENT_BODY), host);
        recap_dialog(s, ICON_QUESTION, pbr_tr(PBR_S_CONSENT_TITLE), consent_text, pbr_tr(PBR_S_BTN_SEND),
                     pbr_tr(PBR_S_BTN_CANCEL), consent_handler);
        return;
    }
    start_recap(s);
    recap_finish(s);
}

/* ---------- Menu > Test connection ---------- */

void recap_test_connection(recap_screen *s)
{
    PbrAiConfig cfg;
    PbrCurlCtx cc;
    PbrAiTransport t;
    char err[200], detail[300], host[128], busy[200];
    static char msg[700]; /* Dialog() keeps the pointer */
    long http = 0;
    int ok, secure;

    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    pbr_ai_endpoint_host(&cfg, host, sizeof host);
    secure = strncmp(cfg.endpoint, "https://", 8) == 0;
    make_transport(&cfg, &cc, &t);
    if (!connect_wifi(s, 0, err, sizeof err)) {
        write_ai_log(&cfg, &cc, "connection test", NULL, err);
        memset(cfg.api_key, 0, sizeof cfg.api_key);
        show_wifi_error(s, err);
        return;
    }
    snprintf(busy, sizeof busy, pbr_tr(PBR_S_BUSY_TEST), host);
    recap_busy(s, busy);
    ok = pbr_ai_check_connectivity(&cfg, &t, &http, detail, sizeof detail);
    write_ai_log(&cfg, &cc, "connection test", NULL, detail);
    if (ok)
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_TEST_OK), host, secure ? pbr_tr(PBR_S_TEST_SECURELY) : "", detail);
    else
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_TEST_FAIL), host, secure ? pbr_tr(PBR_S_TEST_FAIL_TLS) : "",
                 detail);
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    recap_finish(s);
    recap_dialog(s, ok ? ICON_INFORMATION : ICON_WARNING, pbr_tr(PBR_S_TEST_TITLE), msg, "OK", NULL, NULL);
}
