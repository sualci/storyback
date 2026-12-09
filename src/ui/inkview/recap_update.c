/* Menu > Check for updates: asks GitHub for the latest release and, if it is
 * newer and the user agrees, downloads, checks and installs it over the
 * running app (src/app/pbr_update.c). Blocking, under a busy screen, like the
 * connection test: the requests are small and nothing else may run meanwhile
 * (no recap job; checked first). The new version starts on the next launch:
 * after installing, the user is offered to close StoryBack (Home only sends it
 * to the background, where the old version keeps running). */
#include <stdio.h>
#include <string.h>

#include "ai/pbr_ai.h"
#include "ai/pbr_http_curl.h"
#include "app/pbr_update.h"
#include "common/pbr_version.h"
#include "ui/inkview/recap_internal.h"

static PbrUpdateRelease g_release; /* the release offered in the dialog */
static char g_installed[64];       /* version installed in this session, "" if none */

static const char *update_hint(PbrUpdateStatus st)
{
    switch (st) {
        case PBR_UPDATE_ERR_NETWORK: return pbr_tr(PBR_S_UPD_HINT_NETWORK);
        case PBR_UPDATE_ERR_TLS: return pbr_tr(PBR_S_UPD_HINT_TLS);
        case PBR_UPDATE_ERR_TIMEOUT: return pbr_tr(PBR_S_UPD_HINT_TIMEOUT);
        case PBR_UPDATE_ERR_NO_RELEASE: return pbr_tr(PBR_S_UPD_HINT_NO_RELEASE);
        case PBR_UPDATE_ERR_RATE_LIMIT: return pbr_tr(PBR_S_UPD_HINT_RATE_LIMIT);
        case PBR_UPDATE_ERR_MOVED: return pbr_tr(PBR_S_UPD_HINT_MOVED);
        case PBR_UPDATE_ERR_NO_ASSET:
        case PBR_UPDATE_ERR_BAD_RELEASE: return pbr_tr(PBR_S_UPD_HINT_BAD_RELEASE);
        case PBR_UPDATE_ERR_SERVER: return pbr_tr(PBR_S_UPD_HINT_SERVER);
        case PBR_UPDATE_ERR_BAD_RESPONSE: return pbr_tr(PBR_S_UPD_HINT_BAD_RESPONSE);
        case PBR_UPDATE_ERR_TOO_LARGE:
        case PBR_UPDATE_ERR_CHECKSUM: return pbr_tr(PBR_S_UPD_HINT_CHECKSUM);
        case PBR_UPDATE_ERR_NOT_APP: return pbr_tr(PBR_S_UPD_HINT_NOT_APP);
        case PBR_UPDATE_ERR_IO: return pbr_tr(PBR_S_UPD_HINT_IO);
        default: return pbr_tr(PBR_S_ERR_GENERIC);
    }
}

/* Always the system's trust store: `ca_file` in config.txt is for the AI
 * service only (it may hold just a private CA, which would reject GitHub). */
static void make_curl_ctx(PbrCurlCtx *cc)
{
    memset(cc, 0, sizeof *cc);
}

/* Technical log: versions, status and detail. No personal data. */
static void write_update_log(const char *phase, const PbrUpdateResult *r, const PbrCurlCtx *cc)
{
    char when[32];
    FILE *f = recap_open_data_file(RECAP_UPDATE_LOG, "a");
    if (!f) return;
    recap_now_string(when, sizeof when);
    fprintf(f, "[%s] %s: installed=%s latest=%s status=%s http=%ld curl=%s\n  detail=%s\n", when, phase,
            STORYBACK_VERSION, g_release.version[0] ? g_release.version : "-", pbr_update_status_string(r->status),
            r->http_status, cc->curl_version[0] ? cc->curl_version : "?", r->detail[0] ? r->detail : "-");
    fclose(f);
}

static void close_handler(recap_screen *s, int button)
{
    if (button == 1) CloseApp();
    else recap_redraw(s, 1);
}

static void install_handler(recap_screen *s, int button)
{
    static char msg[700];
    char err[200], busy[300], app[512];
    PbrCurlCtx cc;
    PbrUpdateResult r;
    int ok;

    if (button != 1) {
        recap_redraw(s, 1);
        return;
    }
    make_curl_ctx(&cc);
    if (!recap_connect_wifi(s, err, sizeof err)) {
        recap_show_wifi_error(s, err);
        return;
    }
    snprintf(busy, sizeof busy, pbr_tr(PBR_S_BUSY_UPDATE_DOWNLOAD), g_release.version);
    recap_busy(s, busy);
    recap_self_path(app, sizeof app);
    if (recap_ensure_data_dir()) {
        ok = pbr_update_install(&g_release, pbr_http_curl_download, &cc, app, RECAP_DATA_DIR, &r);
    } else {
        memset(&r, 0, sizeof r);
        r.status = PBR_UPDATE_ERR_IO;
        snprintf(r.detail, sizeof r.detail, "cannot create %s", RECAP_DATA_DIR);
        ok = 0;
    }
    write_update_log("install", &r, &cc);
    recap_finish(s);
    if (ok) {
        snprintf(g_installed, sizeof g_installed, "%s", g_release.version);
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_UPDATE_DONE), g_release.version);
        recap_dialog(s, ICON_INFORMATION, pbr_tr(PBR_S_UPDATE_DONE_TITLE), msg, pbr_tr(PBR_S_BTN_CLOSE),
                     pbr_tr(PBR_S_BTN_LATER), close_handler);
        return;
    }
    snprintf(msg, sizeof msg, pbr_tr(PBR_S_UPDATE_INSTALL_FAIL), STORYBACK_VERSION, update_hint(r.status),
             r.detail[0] ? r.detail : pbr_update_status_string(r.status));
    recap_dialog(s, ICON_WARNING, pbr_tr(PBR_S_UPDATE_TITLE), msg, "OK", NULL, NULL);
}

void recap_check_updates(recap_screen *s)
{
    static char msg[700]; /* Dialog() keeps the pointer */
    char err[200];
    PbrCurlCtx cc;
    PbrUpdateResult r;

    if (s->job_active) {
        /* Nothing may replace the app while a recap is being created. */
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_JOB_BUSY_BODY), recap_book_title(&s->job.book));
        recap_dialog(s, ICON_INFORMATION, pbr_tr(PBR_S_JOB_BUSY_TITLE), msg, "OK", NULL, NULL);
        return;
    }
    if (g_installed[0]) {
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_UPDATE_RESTART), g_installed);
        recap_dialog(s, ICON_INFORMATION, pbr_tr(PBR_S_UPDATE_TITLE), msg, pbr_tr(PBR_S_BTN_CLOSE),
                     pbr_tr(PBR_S_BTN_LATER), close_handler);
        return;
    }
    make_curl_ctx(&cc);
    if (!recap_connect_wifi(s, err, sizeof err)) {
        recap_show_wifi_error(s, err);
        return;
    }
    recap_busy(s, pbr_tr(PBR_S_BUSY_UPDATE_CHECK));
    pbr_update_check(pbr_http_curl, &cc, STORYBACK_VERSION, &g_release, &r);
    write_update_log("check", &r, &cc);
    recap_finish(s);

    if (r.status != PBR_UPDATE_OK) {
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_UPDATE_CHECK_FAIL), update_hint(r.status),
                 r.detail[0] ? r.detail : pbr_update_status_string(r.status));
        recap_dialog(s, ICON_WARNING, pbr_tr(PBR_S_UPDATE_TITLE), msg, "OK", NULL, NULL);
    } else if (!g_release.newer) {
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_UPDATE_LATEST), STORYBACK_VERSION, g_release.version);
        recap_dialog(s, ICON_INFORMATION, pbr_tr(PBR_S_UPDATE_TITLE), msg, "OK", NULL, NULL);
    } else if (!pbr_update_installable(&g_release)) {
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_UPDATE_MANUAL), g_release.version, STORYBACK_VERSION,
                 STORYBACK_RELEASES_URL);
        recap_dialog(s, ICON_INFORMATION, pbr_tr(PBR_S_UPDATE_AVAILABLE_TITLE), msg, "OK", NULL, NULL);
    } else {
        snprintf(msg, sizeof msg, pbr_tr(PBR_S_UPDATE_AVAILABLE), g_release.version, STORYBACK_VERSION,
                 STORYBACK_RELEASES_URL, (g_release.zip_size + 1023) / 1024);
        recap_dialog(s, ICON_QUESTION, pbr_tr(PBR_S_UPDATE_AVAILABLE_TITLE), msg, pbr_tr(PBR_S_BTN_INSTALL),
                     pbr_tr(PBR_S_BTN_NOT_NOW), install_handler);
    }
}
