#ifndef PBRECAP_RECAP_INTERNAL_H
#define PBRECAP_RECAP_INTERNAL_H

#include <stdio.h>

#include "common/pbr_i18n.h"
#include "ui/inkview/recap_screen.h"

/* Private interface between the parts of the StoryBack UI:
 *  - recap_screen.c:  views, drawing, navigation and input dispatch.
 *  - recap_layout.c:  recap text -> blocks -> pages.
 *  - recap_actions.c: verification, recap creation, Wi-Fi, logs, launcher.
 *  - recap_menu.c:    header menu (AI settings, test connection, delete recaps,
 *                     check for updates, about).
 *  - recap_update.c:  Menu > Check for updates (GitHub release, download, install). */

/* recap_screen.c */
/* Every size in the UI (fonts, margins, rows, buttons) is written for a screen
 * whose shorter side is RECAP_DESIGN_PX (the 6" 300 dpi PocketBooks, e.g. Verse
 * Pro and Verse Pro Color) and scaled to the actual screen with recap_px(), so
 * the layout keeps its proportions on every model. On a 1072 px screen it
 * returns n unchanged. */
#define RECAP_DESIGN_PX 1072
int recap_px(const recap_screen *s, int n);
const PbrBookPosition *recap_selected_book(const recap_screen *s);
/* "Working..." message below the header (on the start screen while the list
 * loads on entering the app); input is ignored until recap_finish(). */
void recap_busy(recap_screen *s, const char *msg);
/* Repaints the current view. E-ink flashes only when `full` is set or the
 * screen was not ours (s->needs_full); otherwise a soft update, so moving
 * around the app (list, book, closing menus and dialogs) never flashes. */
void recap_redraw(recap_screen *s, int full);
/* Leaves the busy state and repaints the current view. */
void recap_finish(recap_screen *s);
/* Puts back the icon shown inverted by a touch, if any (see s->pressed). */
void recap_unpress(recap_screen *s);
/* Re-reads which books of the list have a saved recap (after deleting them). */
void recap_refresh_saved_flags(recap_screen *s);
/* The book's title, or its file name when the library has none. */
const char *recap_book_title(const PbrBookPosition *b);
/* Every Dialog() and menu of the app opens through these two: they mark the
 * screen as covered (s->modal) until the user closes them, so the recap job
 * never repaints under them. The handler then gets the screen back (Dialog()
 * and OpenMenu() callbacks carry no context). A NULL dialog handler just
 * repaints the screen. */
typedef void (*recap_dialog_fn)(recap_screen *s, int button);
typedef void (*recap_menu_fn)(recap_screen *s, int index);
void recap_dialog(recap_screen *s, int icon, const char *title, const char *text, const char *button1,
                  const char *button2, recap_dialog_fn handler);
void recap_menu(recap_screen *s, imenu *menu, int x, int y, recap_menu_fn handler);
/* 1 when nothing of ours covers the screen (no dialog, menu or busy screen)
 * and the app is in front: it may be repainted or get a notice. */
int recap_screen_is_ours(const recap_screen *s);
/* Shows `title`/`text` with Message() as soon as the screen is ours again;
 * now if it already is. */
void recap_notice(recap_screen *s, int icon, const char *title, const char *text);

/* recap_layout.c */
/* Splits s->recap into blocks and pages for the s->content area. */
void recap_layout_prepare(recap_screen *s);
/* Draws one page starting at `start`. Returns 1 and fills *next when more
 * text remains, 0 at the end. */
int recap_layout_page(recap_screen *s, recap_page start, recap_page *next);

/* recap_actions.c */
int recap_ensure_data_dir(void);
/* Moves the data folder of the "PocketBook Recap" versions (config, consent,
 * cache, saved recaps) to RECAP_DATA_DIR once, before anything is read. */
void recap_migrate_legacy_data(void);
/* Installs the icons and the title in the firmware Applications menu
 * (view.json). Only writes when something changed; result in launcher.log. */
void recap_register_launcher(void);
/* The launcher icon in the embedded size closest to `size` pixels, as a new
 * 8-bit grey bitmap for the start screen (drawn at its own size, never
 * scaled); NULL if it cannot be decoded. Free with free(). */
ibitmap *recap_app_logo(int size);
/* BOOK screen: shows the saved recap of the current position, if any. */
void recap_load_saved(recap_screen *s);
/* "Create recap" / "Try again" / "Update recap": AI settings check, consent,
 * Wi-Fi, then the request runs in a worker thread (one at a time); a timer
 * follows it and shows the result. */
void recap_create(recap_screen *s);
/* 1 while a recap is being created for this book. */
int recap_job_for(const recap_screen *s, long book_id);
/* What the running recap job is doing, for the screen; NULL when none. */
const char *recap_job_status(const recap_screen *s);
/* 1 when the running job can still be cancelled: its worker runs (not while
 * Wi-Fi connects) and it was not cancelled yet. */
int recap_job_cancellable(const recap_screen *s);
/* Cancel button of the BOOK view: stops the running recap (the worker ends
 * within about a second); nothing is saved and the screen goes back to what
 * it showed before. */
void recap_cancel(recap_screen *s);
/* Menu > Test connection (no API key needed). */
void recap_test_connection(recap_screen *s);
/* Connects to Wi-Fi under a busy screen (blocking). Returns 1 when connected;
 * otherwise err holds the firmware's reason. */
int recap_connect_wifi(recap_screen *s, char *err, size_t n);
/* The "Wi-Fi did not connect" dialog, with the firmware's reason. */
void recap_show_wifi_error(recap_screen *s, const char *err);
/* Absolute path of the running StoryBack.app (RECAP_APP_PATH if unknown). */
void recap_self_path(char *out, size_t size);
/* Opens a file inside RECAP_DATA_DIR, creating the folder first. */
FILE *recap_open_data_file(const char *path, const char *mode);
/* Local time as "YYYY-MM-DD HH:MM:SS", for logs. */
void recap_now_string(char *buf, size_t n);

/* recap_update.c */
/* Menu > Check for updates: latest release on GitHub, then download and
 * install it if the user agrees. */
void recap_check_updates(recap_screen *s);

/* Explains that the AI (service, model, token) is set in config.txt, creating
 * the file from the template if missing. */
void recap_show_ai_help(recap_screen *s);

/* recap_menu.c */
void recap_open_menu(recap_screen *s);

#endif
