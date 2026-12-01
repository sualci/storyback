#ifndef PBRECAP_RECAP_INTERNAL_H
#define PBRECAP_RECAP_INTERNAL_H

#include "common/pbr_i18n.h"
#include "ui/inkview/recap_screen.h"

/* Private interface between the parts of the StoryBack UI:
 *  - recap_screen.c:  views, drawing, navigation and input dispatch.
 *  - recap_layout.c:  recap text -> blocks -> pages.
 *  - recap_actions.c: verification, recap creation, Wi-Fi, logs, launcher.
 *  - recap_menu.c:    header menu (AI settings, test connection, delete recaps, about). */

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
void recap_redraw(recap_screen *s, int full);
/* Leaves the busy state and repaints the current view. */
void recap_finish(recap_screen *s);
/* Puts back the icon shown inverted by a touch, if any (see s->pressed). */
void recap_unpress(recap_screen *s);
/* Re-reads which books of the list have a saved recap (after deleting them). */
void recap_refresh_saved_flags(recap_screen *s);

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
/* "Create recap" / "Try again": AI settings check, consent, Wi-Fi, request. */
void recap_create(recap_screen *s);
/* Menu > Test connection (no API key needed). */
void recap_test_connection(recap_screen *s);

/* Explains that the AI (service, model, token) is set in config.txt, creating
 * the file from the template if missing. */
void recap_show_ai_help(recap_screen *s);

/* recap_menu.c */
void recap_open_menu(recap_screen *s);

#endif
