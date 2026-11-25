/* StoryBack UI actions: position verification, recap creation (AI settings
 * check, consent, Wi-Fi, request), the on-device logs and the launcher entry.
 * Drawing is delegated to recap_screen.c. */
#include <errno.h>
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

/* Dialog() callbacks carry no context; the app has a single screen. */
static recap_screen *g_dialog_screen;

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

/* Opens a file inside RECAP_DATA_DIR, creating the folder first. */
static FILE *open_data_file(const char *path, const char *mode)
{
    return recap_ensure_data_dir() ? fopen(path, mode) : NULL;
}

static void now_string(char *buf, size_t n)
{
    time_t now = time(NULL);
    buf[0] = 0;
    strftime(buf, n, "%Y-%m-%d %H:%M:%S", localtime(&now));
}

/* Report of the last position check. Never contains the API key or book text
 * beyond the short tail shown in Technical details. */
static void write_log(const recap_screen *s, int saved)
{
    char when[32];
    FILE *f = open_data_file(RECAP_LOG_FILE, "w");
    if (!f) return;
    now_string(when, sizeof when);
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
    FILE *f = open_data_file(RECAP_AI_LOG_FILE, "a");
    if (!f) return;
    now_string(when, sizeof when);
    pbr_ai_mask_key(cfg->api_key, masked, sizeof masked);
    pbr_ai_endpoint_host(cfg, host, sizeof host);
    fprintf(f, "[%s] %s\n  provider=%s host=%s model=%s key=%s timeout=%lds max_attempts=%d max_chars=%lu\n"
               "  ca_file=%s curl=%s\n",
            when, phase, cfg->provider == PBR_AI_PROVIDER_OPENAI ? "openai" : "gemini", host,
            cfg->model[0] ? cfg->model : "(none)", masked, cfg->timeout_s, cfg->max_attempts,
            (unsigned long)cfg->max_chars, cfg->ca_file[0] ? cfg->ca_file : "(default)",
            cc->curl_version[0] ? cc->curl_version : "?");
    if (r)
        fprintf(f, "  status=%s http=%ld attempts=%d sent=%lu bytes%s tokens=%ld/%ld\n  detail=%s\n",
                pbr_ai_status_string(r->status), r->http_status, r->attempts,
                (unsigned long)r->sent_bytes, r->sent_truncated ? " (final part only)" : "",
                r->prompt_tokens, r->output_tokens, r->message[0] ? r->message : "-");
    if (extra) fprintf(f, "  %s\n", extra);
    fclose(f);
}

/* ---------- launcher entry ---------- */

void recap_register_launcher(void)
{
    char self[512];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    PbrLauncherEntry e;
    PbrLauncherStatus st = PBR_LAUNCHER_ERROR;
    int icons_ok;
    FILE *f;

    /* The entry must point at this very binary, wherever it was copied. */
    if (n > 0 && (size_t)n < sizeof self - 1) self[n] = 0;
    else snprintf(self, sizeof self, "%s", RECAP_APP_PATH);
    e.id = RECAP_APP_ID;
    e.app_path = self;
    e.title = STORYBACK_NAME;
    e.icon = RECAP_ICON_REL;
    e.focused_icon = RECAP_ICON_FOCUSED_REL;

    /* Icons first: the menu entry never points at a missing file. */
    icons_ok = (mkdir(RECAP_ICON_DIR, 0755) == 0 || errno == EEXIST) &&
               pbr_launcher_write_file_if_changed("/mnt/ext1/" RECAP_ICON_REL, storyback_icon_bmp,
                                                  sizeof storyback_icon_bmp) &&
               pbr_launcher_write_file_if_changed("/mnt/ext1/" RECAP_ICON_FOCUSED_REL,
                                                  storyback_icon_focused_bmp,
                                                  sizeof storyback_icon_focused_bmp);
    if (icons_ok) st = pbr_launcher_register(RECAP_LAUNCHER_CONFIG, RECAP_LAUNCHER_BACKUP, &e);

    if ((f = open_data_file(RECAP_LAUNCHER_LOG, "w")) != NULL) {
        fprintf(f, "app=%s\nicons=%s\nview.json: %s\n", self, icons_ok ? "ok" : "FAILED",
                icons_ok ? pbr_launcher_status_string(st) : "skipped");
        fclose(f);
    }
}

/* ---------- BOOK screen state ---------- */

static void set_error(recap_screen *s, const char *title, const char *hint, const char *detail)
{
    snprintf(s->error_title, sizeof s->error_title, "%s", title);
    snprintf(s->error_hint, sizeof s->error_hint, "%s", hint);
    snprintf(s->error_detail, sizeof s->error_detail, "%s", detail ? detail : "");
    s->state = RECAP_ERROR;
}

static void show_recap(recap_screen *s, long long created)
{
    s->state = RECAP_READY;
    s->saved_created = created;
    s->page = 0;
    recap_layout_prepare(s);
}

void recap_load_saved(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    PbrRecapStoreInfo info;
    if (!b) return;
    s->saved[s->selected] = pbr_recap_store_load(RECAP_STORE_DIR, b, s->recap, sizeof s->recap, &info);
    if (s->saved[s->selected]) show_recap(s, info.created);
    else s->state = RECAP_NONE;
}

/* Re-reads the chosen book's position and verifies it against the EPUB. */
static int verify_selected(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    int saved = 0;
    if (!b) return 0;
    recap_busy(s, "Checking your position in the book...");
    pbr_recap_session_refresh_book(&s->session, b, &s->report);
    if (s->report.ok && !s->report.from_cache && recap_ensure_data_dir())
        saved = pbr_recap_session_save(&s->session, RECAP_CACHE_FILE);
    pbr_recap_format(&s->report, s->text, sizeof s->text);
    write_log(s, saved);
    return s->report.ok;
}

void recap_show_details(recap_screen *s)
{
    verify_selected(s);
    s->view = VIEW_DETAILS;
    recap_finish(s);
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

/* Returns 1 when connected; otherwise fills err with the firmware's reason. */
static int connect_wifi(recap_screen *s, char *err, size_t n)
{
    int rc;
    const char *e;
    if (QueryNetwork() & NET_CONNECTED) return 1;
    recap_busy(s, "Connecting to Wi-Fi...");
    rc = NetConnect(NULL);
    if (rc == NET_OK) return 1;
    e = NetError(rc);
    snprintf(err, n, "Wi-Fi error %d%s%s", rc, e ? ": " : "", e ? e : "");
    return 0;
}

#define WIFI_TITLE "No Wi-Fi connection"
#define WIFI_HINT "Turn Wi-Fi on and make sure a known network is in range, then try again."

static void run_recap(recap_screen *s)
{
    PbrAiConfig cfg;
    PbrCurlCtx cc;
    PbrAiTransport t;
    PbrAiResult r;
    char err[300], detail[400];
    char *text = NULL;
    size_t len = 0;
    const PbrBookPosition *b = recap_selected_book(s);

    if (!b) return;
    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    make_transport(&cfg, &cc, &t);

    if (!verify_selected(s)) {
        set_error(s, "Your position could not be checked", pbr_recap_error_hint(&s->report), s->report.error);
        return;
    }
    if (!connect_wifi(s, err, sizeof err)) {
        set_error(s, WIFI_TITLE, WIFI_HINT, err);
        write_ai_log(&cfg, &cc, "recap", NULL, err);
        return;
    }
    recap_busy(s, "Preparing the text you have read...");
    if (!pbr_recap_session_read_text(&s->session, &text, &len, err, sizeof err)) {
        set_error(s, "The book could not be read", err, NULL);
        write_ai_log(&cfg, &cc, "recap", NULL, err);
        return;
    }
    recap_busy(s, "Creating your recap...\n\nThis can take up to a minute.");
    pbr_ai_generate_recap(&cfg, &t, text, len, &r);
    free(text);

    if (r.status == PBR_AI_OK) {
        pbr_ai_format_recap(&r, s->recap, sizeof s->recap);
        s->saved[s->selected] =
            pbr_recap_store_save(RECAP_STORE_DIR, b, s->session.file_size, s->session.file_mtime, s->recap);
        show_recap(s, (long long)time(NULL));
    } else {
        if (r.http_status)
            snprintf(detail, sizeof detail, "%s (HTTP %ld): %s", pbr_ai_status_string(r.status), r.http_status,
                     r.message);
        else
            snprintf(detail, sizeof detail, "%s: %s", pbr_ai_status_string(r.status), r.message);
        set_error(s, "The recap could not be created", pbr_ai_status_hint(r.status), detail);
    }
    write_ai_log(&cfg, &cc, "recap", &r, NULL);
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    pbr_ai_result_free(&r);
}

/* ---------- AI settings (config.txt is edited outside the app) ---------- */

static void message_closed(int button)
{
    (void)button;
    if (g_dialog_screen) recap_redraw(g_dialog_screen, 1);
}

/* Writes the commented template to config.txt unless the file already exists. */
static void ensure_config_file(void)
{
    struct stat sb;
    FILE *f;
    if (stat(RECAP_CONFIG_FILE, &sb) == 0) return;
    if ((f = open_data_file(RECAP_CONFIG_FILE, "wb")) != NULL) {
        fwrite(storyback_config_example, 1, sizeof storyback_config_example, f);
        fclose(f);
    }
}

/* Explains where the AI is configured. `title` is "AI settings" from the menu
 * and a "not set up yet" title when a recap was requested without settings. */
void recap_show_ai_help(recap_screen *s, const char *title)
{
    PbrAiConfig cfg;
    char host[128];
    static char msg[900]; /* Dialog() keeps the pointer */
    int n;

    g_dialog_screen = s;
    ensure_config_file();
    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    pbr_ai_endpoint_host(&cfg, host, sizeof host);
    n = snprintf(msg, sizeof msg,
                 "To set up the AI, connect the reader to a computer and edit this file:\n\n"
                 "system/storyback/config.txt\n\n"
                 "There you choose the AI service (host), the model and your access token. It works "
                 "with Google Gemini, OpenAI-compatible services and your own AI running on a "
                 "computer at home.\n\nNeed help? See %s\n\n",
                 STORYBACK_URL);
    if (pbr_ai_config_ready(&cfg))
        snprintf(msg + n, sizeof msg - (size_t)n, "Now: %s, model %s%s.", host,
                 cfg.model[0] ? cfg.model : "(none)", cfg.api_key[0] ? ", token set" : ", no token");
    else
        snprintf(msg + n, sizeof msg - (size_t)n, "Now: not set up yet.");
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    Dialog(ICON_INFORMATION, title, msg, "OK", NULL, message_closed);
}

/* ---------- "Create recap" ---------- */

/* The user agreed to send text to this host. Remembered per host, so changing
 * the service in config.txt asks again. The consent file of the Gemini-only
 * versions (free text) counts for Gemini's host. */
#define LEGACY_CONSENT "The user agreed to send the text read to Google Gemini."
#define GEMINI_HOST "generativelanguage.googleapis.com"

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

static void consent_handler(int button)
{
    recap_screen *s = g_dialog_screen;
    PbrAiConfig cfg;
    char host[128];
    FILE *f;
    if (!s) return;
    if (button != 1) {
        recap_redraw(s, 1); /* back to the book, nothing sent */
        return;
    }
    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    pbr_ai_endpoint_host(&cfg, host, sizeof host);
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    if ((f = open_data_file(RECAP_CONSENT_FILE, "w")) != NULL) {
        fprintf(f, "%s\n", host);
        fclose(f);
    }
    run_recap(s);
    recap_finish(s);
}

void recap_create(recap_screen *s)
{
    PbrAiConfig cfg;
    char host[128];
    int ready;
    static char consent_text[800]; /* Dialog() keeps the pointer */

    if (!recap_selected_book(s)) return;
    g_dialog_screen = s;
    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    ready = pbr_ai_config_ready(&cfg);
    pbr_ai_endpoint_host(&cfg, host, sizeof host);
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    if (!ready) {
        ensure_config_file();
        Dialog(ICON_WARNING, "No AI configured",
               "No AI is set up yet. Edit system/storyback/config.txt on the reader to choose the service, "
               "model and token (see Menu > AI settings).",
               "OK", NULL, message_closed);
        return;
    }
    if (!consent_given(host)) {
        snprintf(consent_text, sizeof consent_text,
                 "A part of the book you have read will be sent to the configured AI (%s) to write the "
                 "recap. The terms and conditions of that AI service apply.\n\nSend now?",
                 host);
        Dialog(ICON_QUESTION, "Send the text you have read", consent_text, "Send", "Cancel", consent_handler);
        return;
    }
    run_recap(s);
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

    g_dialog_screen = s;
    pbr_ai_config_load(&cfg, RECAP_CONFIG_FILE);
    pbr_ai_endpoint_host(&cfg, host, sizeof host);
    secure = strncmp(cfg.endpoint, "https://", 8) == 0;
    make_transport(&cfg, &cc, &t);
    if (!connect_wifi(s, err, sizeof err)) {
        snprintf(msg, sizeof msg, "%s\n\n%s", WIFI_HINT, err);
        write_ai_log(&cfg, &cc, "connection test", NULL, err);
        recap_finish(s);
        Dialog(ICON_WARNING, WIFI_TITLE, msg, "OK", NULL, message_closed);
        return;
    }
    snprintf(busy, sizeof busy, "Testing the connection to %s...", host);
    recap_busy(s, busy);
    ok = pbr_ai_check_connectivity(&cfg, &t, &http, detail, sizeof detail);
    write_ai_log(&cfg, &cc, "connection test", NULL, detail);
    if (ok)
        snprintf(msg, sizeof msg, "The reader can reach %s%s.\n\n(%s)", host, secure ? " securely" : "", detail);
    else
        snprintf(msg, sizeof msg,
                 "%s could not be reached. Check the endpoint in config.txt (Menu > AI settings)%s.\n\n(%s)",
                 host, secure ? ". If Wi-Fi works, also check that the date and time of the reader are correct" : "",
                 detail);
    memset(cfg.api_key, 0, sizeof cfg.api_key);
    recap_finish(s);
    Dialog(ok ? ICON_INFORMATION : ICON_WARNING, "Connection test", msg, "OK", NULL, message_closed);
}
