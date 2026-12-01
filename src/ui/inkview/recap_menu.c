/* StoryBack header menu: AI settings (where to configure the AI), connection
 * test, delete saved recaps, about. The AI service, model and token are set by
 * editing config.txt (see tools/config.example.txt); the app never asks for
 * them on screen. */
#include <stdio.h>
#include <string.h>

#include "app/pbr_recap_store.h"
#include "common/pbr_version.h"
#include "ui/inkview/recap_internal.h"

enum { MENU_AI = 1, MENU_TEST, MENU_DELETE, MENU_ABOUT };

/* Menu and dialog callbacks carry no context; there is one screen. */
static recap_screen *g_s;

static void redraw_now(int button)
{
    (void)button;
    if (g_s) recap_redraw(g_s, 1);
}

/* Short confirmation that closes by itself. */
static void notify(const char *title, const char *text)
{
    recap_redraw(g_s, 1);
    Message(ICON_INFORMATION, title, text, 3000);
}

static void warn(const char *title, const char *text)
{
    recap_redraw(g_s, 1);
    Dialog(ICON_WARNING, title, text, "OK", NULL, redraw_now);
}

/* Opens a menu right-aligned under the header's menu button. */
static void open_menu_at_button(imenu *menu, iv_menuhandler handler)
{
    irect r = GetMenuRect(menu);
    int x = g_s->screen_w - r.w - 8;
    OpenMenu(menu, 0, x < 0 ? 0 : x, g_s->header.y + g_s->header.h, handler);
}

static void delete_confirmed(int button)
{
    static char msg[160];
    int n;
    if (button != 1) {
        redraw_now(button);
        return;
    }
    n = pbr_recap_store_clear(RECAP_STORE_DIR);
    recap_refresh_saved_flags(g_s);
    if (n < 0) {
        warn(pbr_tr(PBR_S_SAVED_RECAPS), pbr_tr(PBR_S_DELETE_FAILED));
        return;
    }
    snprintf(msg, sizeof msg, pbr_tr(n == 1 ? PBR_S_DELETED_ONE : PBR_S_DELETED_MANY), n);
    notify(pbr_tr(PBR_S_SAVED_RECAPS), msg);
}

static void main_selected(int index)
{
    static char about[500], about_title[80]; /* Dialog() keeps the pointers */
    recap_unpress(g_s); /* the menu icon stayed inverted while the menu was open */
    switch (index) {
        case MENU_AI: recap_show_ai_help(g_s); return;
        case MENU_TEST: recap_test_connection(g_s); return;
        case MENU_DELETE:
            Dialog(ICON_QUESTION, pbr_tr(PBR_S_MENU_DELETE), pbr_tr(PBR_S_DELETE_BODY), pbr_tr(PBR_S_BTN_DELETE),
                   pbr_tr(PBR_S_BTN_CANCEL), delete_confirmed);
            return;
        case MENU_ABOUT:
            snprintf(about, sizeof about, pbr_tr(PBR_S_ABOUT_BODY), STORYBACK_NAME, STORYBACK_VERSION,
                     STORYBACK_AUTHOR, STORYBACK_URL);
            snprintf(about_title, sizeof about_title, pbr_tr(PBR_S_MENU_ABOUT), STORYBACK_NAME);
            Dialog(ICON_INFORMATION, about_title, about, "OK", NULL, redraw_now);
            return;
        default: recap_redraw(g_s, 1); return;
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
        {ITEM_ACTIVE, MENU_ABOUT, about_label, NULL},
        {0, 0, NULL, NULL},
    };
    /* Labels are filled in on every open, in the current language. */
    snprintf(about_label, sizeof about_label, pbr_tr(PBR_S_MENU_ABOUT), STORYBACK_NAME);
    menu[1].text = (char *)pbr_tr(PBR_S_MENU_AI);
    menu[2].text = (char *)pbr_tr(PBR_S_MENU_TEST);
    menu[3].text = (char *)pbr_tr(PBR_S_MENU_DELETE);
    g_s = s;
    open_menu_at_button(menu, main_selected);
}
