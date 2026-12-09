/* StoryBack header menu: AI settings (where to configure the AI), connection
 * test, delete saved recaps, check for updates, about. The AI service, model and token are set by
 * editing config.txt (see tools/config.example.txt); the app never asks for
 * them on screen. */
#include <stdio.h>
#include <string.h>

#include "app/pbr_recap_store.h"
#include "common/pbr_version.h"
#include "ui/inkview/recap_internal.h"

enum { MENU_AI = 1, MENU_TEST, MENU_DELETE, MENU_UPDATE, MENU_ABOUT };

/* Short confirmation that closes by itself. */
static void notify(recap_screen *s, const char *title, const char *text)
{
    recap_redraw(s, 0);
    Message(ICON_INFORMATION, title, text, 3000);
}

static void warn(recap_screen *s, const char *title, const char *text)
{
    recap_redraw(s, 0);
    recap_dialog(s, ICON_WARNING, title, text, "OK", NULL, NULL);
}

static void delete_confirmed(recap_screen *s, int button)
{
    static char msg[160];
    int n;
    if (button != 1) {
        recap_redraw(s, 0);
        return;
    }
    n = pbr_recap_store_clear(RECAP_STORE_DIR);
    recap_refresh_saved_flags(s);
    if (n < 0) {
        warn(s, pbr_tr(PBR_S_SAVED_RECAPS), pbr_tr(PBR_S_DELETE_FAILED));
        return;
    }
    snprintf(msg, sizeof msg, pbr_tr(n == 1 ? PBR_S_DELETED_ONE : PBR_S_DELETED_MANY), n);
    notify(s, pbr_tr(PBR_S_SAVED_RECAPS), msg);
}

static void main_selected(recap_screen *s, int index)
{
    static char about[500], about_title[80]; /* Dialog() keeps the pointers */
    recap_unpress(s); /* the menu icon stayed inverted while the menu was open */
    switch (index) {
        case MENU_AI: recap_show_ai_help(s); return;
        case MENU_TEST: recap_test_connection(s); return;
        case MENU_DELETE:
            recap_dialog(s, ICON_QUESTION, pbr_tr(PBR_S_MENU_DELETE), pbr_tr(PBR_S_DELETE_BODY),
                         pbr_tr(PBR_S_BTN_DELETE), pbr_tr(PBR_S_BTN_CANCEL), delete_confirmed);
            return;
        case MENU_UPDATE: recap_check_updates(s); return;
        case MENU_ABOUT:
            snprintf(about, sizeof about, pbr_tr(PBR_S_ABOUT_BODY), STORYBACK_NAME, STORYBACK_VERSION,
                     STORYBACK_AUTHOR, STORYBACK_URL);
            snprintf(about_title, sizeof about_title, pbr_tr(PBR_S_MENU_ABOUT), STORYBACK_NAME);
            recap_dialog(s, ICON_INFORMATION, about_title, about, "OK", NULL, NULL);
            return;
        default: recap_redraw(s, 0); return;
    }
}

void recap_open_menu(recap_screen *s)
{
    static char about_label[80];
    static imenu menu[] = {
        {ITEM_HEADER, 0, (char *)STORYBACK_NAME, NULL},
        {ITEM_ACTIVE, MENU_AI, NULL, NULL},
        {ITEM_ACTIVE, MENU_TEST, NULL, NULL},
        {ITEM_ACTIVE, MENU_DELETE, NULL, NULL},
        {ITEM_SEPARATOR, 0, NULL, NULL},
        {ITEM_ACTIVE, MENU_UPDATE, NULL, NULL},
        {ITEM_ACTIVE, MENU_ABOUT, about_label, NULL},
        {0, 0, NULL, NULL},
    };
    irect r;
    int x;
    /* Labels are filled in on every open, in the current language. */
    snprintf(about_label, sizeof about_label, pbr_tr(PBR_S_MENU_ABOUT), STORYBACK_NAME);
    menu[1].text = (char *)pbr_tr(PBR_S_MENU_AI);
    menu[2].text = (char *)pbr_tr(PBR_S_MENU_TEST);
    menu[3].text = (char *)pbr_tr(PBR_S_MENU_DELETE);
    menu[5].text = (char *)pbr_tr(PBR_S_MENU_UPDATE);
    /* Right-aligned under the header's menu button. */
    r = GetMenuRect(menu);
    x = s->screen_w - r.w - 8;
    recap_menu(s, menu, x < 0 ? 0 : x, s->header.y + s->header.h, main_selected);
}
