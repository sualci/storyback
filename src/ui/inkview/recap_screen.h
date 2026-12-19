#ifndef PBRECAP_RECAP_SCREEN_H
#define PBRECAP_RECAP_SCREEN_H

#include <inkview.h>

#include "ai/pbr_http_curl.h"
#include "app/pbr_recap_job.h"
#include "app/pbr_recap_session.h"
#include "app/pbr_recap_store.h"

/* StoryBack UI. Every screen shows the firmware status bar, then the app
 * header, packed for each view with no gaps (LIST: [home] StoryBack
 * [refresh][menu]; BOOK: [back] StoryBack [menu]) and the content:
 *  - LIST: unfinished EPUBs already started (cover, title, author, % read),
 *          from explorer-3.db (read-only snapshot).
 *  - BOOK: a strip with the book data, and below it the saved recap of the
 *          current position (paginated), or the one of an earlier position
 *          with an "Update recap" button, or the button to create it, or the
 *          last error with a retry button.
 * All logic lives in src/app, src/position and src/ai. The UI is split into
 * recap_screen.c (shared drawing, lifecycle, input), recap_list.c and
 * recap_book.c (the two views), recap_layout.c (recap pagination),
 * recap_actions.c (recap job, Wi-Fi, logs), recap_menu.c (header menu) and
 * recap_update.c (in-app updates); see recap_internal.h. Only the functions
 * below are used by main.c. */

/* Device paths. The firmware database is only ever read (copied byte by byte
 * into RECAP_TMP_DIR, see pbr_position_db.h). The app's own files live in
 * RECAP_DATA_DIR, never inside the firmware folders. */
#define RECAP_FIRMWARE_DB "/mnt/ext1/system/explorer-3/explorer-3.db"
#define RECAP_TMP_DIR "/tmp"
#define RECAP_DATA_DIR "/mnt/ext1/system/storyback"
/* The reader's own settings; its `language=` line picks the app language by default. */
#define RECAP_FIRMWARE_CONFIG "/mnt/ext1/system/config/global.cfg"
/* Data folder of the versions named "PocketBook Recap"; moved to RECAP_DATA_DIR
 * on the first start (see recap_migrate_legacy_data). */
#define RECAP_LEGACY_DATA_DIR "/mnt/ext1/system/pbrecap"
#define RECAP_CACHE_FILE RECAP_DATA_DIR "/extract.cache"
#define RECAP_LOG_FILE RECAP_DATA_DIR "/recap.log"
#define RECAP_CONFIG_FILE RECAP_DATA_DIR "/config.txt"   /* provider, endpoint, api_key, model */
#define RECAP_CONSENT_FILE RECAP_DATA_DIR "/consent"     /* host the user agreed to send text to */
#define RECAP_STORE_DIR RECAP_DATA_DIR "/recaps"         /* one recap per book */
#define RECAP_AI_LOG_FILE RECAP_DATA_DIR "/recap_ai.log" /* metadata only, never the key/text */
#define RECAP_UPDATE_LOG RECAP_DATA_DIR "/update.log"    /* update checks and installs */

/* Launcher (Applications menu) entry: title and icon, see pbr_launcher.h. */
#define RECAP_APP_ID "U_storyback"
#define RECAP_APP_PATH "/mnt/ext1/applications/StoryBack.app" /* if /proc/self/exe fails */
#define RECAP_LAUNCHER_CONFIG "/mnt/ext1/system/config/desktop/view.json"
#define RECAP_LAUNCHER_BACKUP RECAP_LAUNCHER_CONFIG ".storyback-backup"
#define RECAP_ICON_DIR "/mnt/ext1/applications/icons"
#define RECAP_ICON_REL "applications/icons/storyback.bmp"   /* relative to /mnt/ext1 */
#define RECAP_ICON_FOCUSED_REL "applications/icons/storyback_f.bmp"
#define RECAP_LAUNCHER_LOG RECAP_DATA_DIR "/launcher.log"

#define RECAP_MAX_BOOKS 30
#define RECAP_MAX_BLOCKS 96
#define RECAP_MAX_PAGES 40

typedef struct {
    int x, y, w, h;
} recap_rect;

typedef enum { VIEW_LIST = 0, VIEW_BOOK } recap_view;

/* What the BOOK screen shows below the book strip. */
typedef enum { RECAP_NONE = 0, RECAP_READY, RECAP_ERROR } recap_state;

typedef enum { BLOCK_HEADING = 0, BLOCK_PARA, BLOCK_BULLET, BLOCK_NOTE } recap_block_type;

typedef struct {
    recap_block_type type;
    int start, len;           /* byte range in recap_screen.recap_layout */
} recap_block;

typedef struct {
    int block, offset;        /* first block of the page and offset inside it */
} recap_page;

typedef struct {
    int screen_w, screen_h;        /* y = 0 is the first row below the status bar */
    int scale;                     /* shorter screen side; see recap_px() */
    ifont *header_font, *title_font, *heading_font, *body_font, *small_font, *button_font, *splash_font;
    ibitmap *logo;   /* launcher icon, for the start screen; ours, freed on exit */
    /* Icons, only from the firmware theme (GetResource); NULL when the theme
     * lacks one, and then nothing is drawn. Owned by InkView, never freed,
     * except icon_row, icon_up and icon_down: our own mirrored / rotated
     * copies of theme icons. */
    ibitmap *icon_home, *icon_menu, *icon_refresh, *icon_back;
    ibitmap *icon_prev, *icon_next;   /* small "<" and ">" of the pager */
    ibitmap *icon_row;                /* ">" at the end of each list row; ours, mirrored "back" */
    ibitmap *icon_up, *icon_down;     /* small "^" and "v" of the list; ours, rotated icon_prev */
    recap_view view;
    const char *busy;          /* status text while working, NULL when idle */
    /* The screen shows something not ours (the launcher, another app) or every
     * pixel changed (dark mode switched): the next repaint flashes to leave no
     * ghost. Every other repaint is a soft (non-flashing) update. */
    int needs_full;

    /* layout, shared by every screen */
    recap_rect header;
    /* set per view by layout_header() (recap_screen.c); a hidden button has an empty rect */
    recap_rect back_button, home_button, refresh_button, menu_button;
    recap_rect footer_prev, footer_mid, footer_next;
    /* Icon shown inverted (white on black) while it is touched; empty when
     * none. Every full repaint clears it. */
    recap_rect pressed;
    int pressed_square;        /* the pressed button is square (inverted whole), not a disc */
    int content_top;           /* first row below the header */
    /* BOOK; update_button and cancel_button are placed when drawn (empty when
     * not shown). Cancel stops this book's recap job: where "Create recap" is,
     * or in the title row while an earlier recap is being updated. */
    recap_rect strip, recap_title_row, content, primary_button, update_button, cancel_button;
    /* LIST: a vertical list to the bottom edge; rows_per_page full rows plus
     * the top of the next one; square "^" / "v" buttons in the bottom corners */
    int list_top, rows_per_page, row_h;
    recap_rect list_up, list_down;

    /* LIST; reloaded from scratch when the app comes back to the front */
    int list_loaded;
    int list_stale;            /* back to the front on a book's page: reload on going back to the list */
    int in_background;         /* the reader switched to another app */
    char list_error[200];
    PbrBookPosition books[RECAP_MAX_BOOKS];
    int book_count, list_first;   /* list_first: first book shown */
    ibitmap *thumbs[RECAP_MAX_BOOKS];
    int thumb_tried[RECAP_MAX_BOOKS];
    int saved[RECAP_MAX_BOOKS];

    /* BOOK */
    int selected;
    ibitmap *cover;
    recap_state state;
    PbrRecapStoreInfo saved_info; /* the shown recap: when, for which page, current or earlier */
    char error_title[120], error_hint[400], error_detail[300];

    /* position verification; `text` is the technical report written to recap.log */
    PbrRecapSession session;
    PbrRecapReport report;
    char text[4096];

    /* recap text and its pages */
    char recap[16384];         /* as stored / produced */
    char recap_layout[16384];  /* recap split into NUL-terminated blocks */
    recap_block blocks[RECAP_MAX_BLOCKS];
    int block_count;
    recap_page pages[RECAP_MAX_PAGES];
    int page_count, page;

    /* Recap being created in a worker thread, one at a time, while the app
     * stays usable (see recap_actions.c). The worker only touches `job`; its
     * book (job.book) is only read, so the screen may read it too. */
    PbrRecapJob job;
    PbrCurlCtx job_curl;
    int job_active;            /* from "Create" until its result is handled; the
                                * job stage is IDLE while Wi-Fi connects */
    int job_shown_stage;       /* last PbrJobStage drawn */

    /* A dialog or menu of ours is open: nothing is repainted under it. */
    int modal;
    /* Notice waiting for the screen to be ours again (no dialog, not busy,
     * in front): the result of a recap made for another screen. */
    int notice_pending, notice_icon;
    char notice_title[160], notice_text[600];
} recap_screen;

void recap_screen_init(recap_screen *s);
void recap_screen_show(recap_screen *s);
/* Dark mode switched on or off: repaints with a flash (covers are drawn the
 * other way round). */
void recap_screen_inversion_changed(recap_screen *s);
void recap_screen_background(recap_screen *s);
void recap_screen_foreground(recap_screen *s);
int recap_screen_pointer_down(recap_screen *s, int x, int y);
int recap_screen_pointer_up(recap_screen *s, int x, int y);
int recap_screen_key_up(recap_screen *s, int key);
void recap_screen_destroy(recap_screen *s);

#endif
