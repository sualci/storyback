/* StoryBack UI: shared drawing, the header, the start screen, dialogs and
 * menus, lifecycle, navigation and input dispatch. The views are in
 * recap_list.c (LIST) and recap_book.c (BOOK); see recap_internal.h. */
#include "ui/inkview/recap_screen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai/pbr_http_curl.h"
#include "common/pbr_version.h"
#include "ui/inkview/recap_internal.h"

/* Sizes in design pixels (a 1072 px wide screen), always passed through px(). */
#define ICON_BTN 96      /* touch width of a header icon button */
#define HEADER_H 98      /* roomy: the theme icons are never squeezed */
#define LOGO 122         /* start screen: logo size, the largest embedded launcher icon */
#define LOGO_GAP 24      /* start screen: between the logo and the app name */
#define SPLASH_FONT 64

/* ---------- helpers ---------- */

int recap_in_rect(const recap_rect *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

recap_rect recap_rect_make(int x, int y, int w, int h)
{
    recap_rect r;
    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;
    return r;
}

void recap_date_string(long long t, char *buf, size_t n)
{
    time_t tt = (time_t)t;
    buf[0] = 0;
    if (t > 0) strftime(buf, n, "%Y-%m-%d", localtime(&tt));
}

const PbrBookPosition *recap_selected_book(const recap_screen *s)
{
    return s->selected >= 0 && s->selected < s->book_count ? &s->books[s->selected] : NULL;
}

const char *recap_book_title(const PbrBookPosition *b)
{
    const char *slash;
    if (b->title[0]) return b->title;
    slash = strrchr(b->path, '/');
    return slash ? slash + 1 : b->path;
}

const char *recap_book_author(const PbrBookPosition *b)
{
    return b->author[0] ? b->author : pbr_tr(PBR_S_UNKNOWN_AUTHOR);
}

/* Icons come only from the firmware theme. The names are not public API and
 * may change with the firmware: a missing one is simply not drawn (its touch
 * area and keys still work). */
static ibitmap *theme_icon(const char *name)
{
    return IsResourcePresent(name) ? GetResource(name, NULL) : NULL;
}

/* Left-right mirrored copy of a theme icon (the theme has no ">" matching
 * its "<" chevron). The copy is ours and is freed on exit. */
static ibitmap *mirrored_icon(const ibitmap *b)
{
    ibitmap *m = b ? CopyBitmap(b) : NULL;
    if (m) MirrorBitmap(m, XMIRROR);
    return m;
}

/* Copy of a theme icon turned a quarter (rows become columns): the "<" chevron
 * becomes "^", or "v" with `down`. 8-bit icons only; for any other depth NULL,
 * and the arrow is then not drawn. The copy is ours and is freed on exit. */
static ibitmap *rotated_icon(const ibitmap *b, int down)
{
    ibitmap *r;
    int x, y, scan;
    if (!b || b->depth != 8) return NULL;
    scan = (b->height + 3) & ~3; /* rows padded to 4 bytes, like the theme's */
    r = malloc(sizeof *r + (size_t)scan * b->width);
    if (!r) return NULL;
    r->width = b->height;
    r->height = b->width;
    r->depth = 8;
    r->scanline = (unsigned short)scan;
    for (y = 0; y < r->height; y++)
        for (x = 0; x < r->width; x++)
            r->data[y * scan + x] = b->data[x * b->scanline + (down ? b->width - 1 - y : y)];
    return r;
}

/* ---------- drawing primitives ---------- */

int recap_px(const recap_screen *s, int n)
{
    return (n * s->scale + RECAP_DESIGN_PX / 2) / RECAP_DESIGN_PX;
}

/* Where recap_draw_icon() puts `icon` in `r`: centered, cropped to `r`. */
static recap_rect icon_area(const ibitmap *icon, const recap_rect *r)
{
    const int bw = icon->width < r->w ? icon->width : r->w;
    const int bh = icon->height < r->h ? icon->height : r->h;
    return recap_rect_make(r->x + (r->w - bw) / 2, r->y + (r->h - bh) / 2, bw, bh);
}

void recap_draw_icon(const ibitmap *icon, const recap_rect *r)
{
    recap_rect a;
    if (!icon) return;
    a = icon_area(icon, r);
    DrawBitmapArea(a.x, a.y, icon, (icon->width - a.w) / 2, (icon->height - a.h) / 2, a.w, a.h);
}

void recap_draw_button(const recap_screen *s, const recap_rect *r, ifont *font, const char *label, int filled)
{
    const int pad = px(s, 8);
    FillArea(r->x, r->y, r->w, r->h, filled ? BLACK : WHITE);
    DrawRect(r->x, r->y, r->w, r->h, BLACK);
    if (!filled) DrawRect(r->x + 1, r->y + 1, r->w - 2, r->h - 2, BLACK);
    SetFont(font, filled ? WHITE : BLACK);
    DrawTextRect(r->x + pad, r->y, r->w - 2 * pad, r->h, label, ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
}

void recap_draw_progress(int x, int y, int w, int h, int percent)
{
    DrawRect(x, y, w, h, BLACK);
    if (percent > 0) FillArea(x + 2, y + 2, (w - 4) * percent / 100, h - 4, DGRAY);
}

int recap_draw_title(int x, int y, int w, int max_h, const char *title)
{
    const int flags = ALIGN_LEFT | VALIGN_TOP | DOTS;
    int h = TextRectHeight(w, title, flags);
    if (h > max_h) h = max_h;
    DrawTextRect(x, y, w, h, title, flags);
    return h;
}

int recap_draw_cover(const recap_screen *s, const ibitmap *bm, int x, int y, int w, int h, ifont *font,
                     const char *title)
{
    const int pad = px(s, 8);
    if (bm) {
        const int bx = x + (w - (int)bm->width) / 2, by = y + (h - (int)bm->height) / 2;
        const int cx = bx < x ? x : bx, cy = by < y ? y : by;
        DrawBitmap(cx, cy, bm);
        /* In dark mode the firmware inverts the whole screen: a cover inverted
         * here first is shown the right way round, not as a negative. */
        if (IvGetScreenModeInversion()) InvertArea(cx, cy, bm->width, bm->height);
        return cy + (int)bm->height;
    }
    /* Placeholder: grey card with the title. */
    FillArea(x, y, w, h, LGRAY);
    DrawRect(x, y, w, h, DGRAY);
    SetFont(font, BLACK);
    DrawTextRect(x + pad, y + pad, w - 2 * pad, h - 2 * pad, title, ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
    return y + h;
}

/* 1 on a colour screen (e.g. Verse Pro Color): colour covers, and the app name
 * in colour on the start screen. 0 on black-and-white ones, which stay as they
 * were. InkView has no "is colour" call, so this goes by the screen canvas:
 * 24/32 bits per pixel on colour screens, 8 on grey ones. No canvas counts as
 * grey. */
static int color_screen(void)
{
    const icanvas *c = GetCanvas();
    return c && c->depth >= 24;
}

ibitmap *recap_load_cover(const char *path, int w, int h)
{
    if (color_screen()) return GetBookCoverEx(path, w, h, kFmtRGB24);
    return GetBookCover(path, w, h);
}

/* Colours of the app name on the start screen of colour readers, as 0xRRGGBB. */
#define BRAND_DARK 0xE65100  /* orange */
#define BRAND_LIGHT 0xF9A825 /* dark yellow */

/* A colour as it should end up on screen: in dark mode the firmware inverts
 * the whole screen, so it is drawn inverted here first. */
static int screen_color(int rgb)
{
    return IvGetScreenModeInversion() ? rgb ^ 0xFFFFFF : rgb;
}

/* The app name on the start screen, centred in `r` with `font`: on a colour
 * screen "Story" in orange and "Back" in dark yellow; black on other screens.
 * The header's name is always black (draw_header). */
static void draw_app_name(const recap_rect *r, ifont *font)
{
    static const char first[] = "Story", second[] = "Back"; /* STORYBACK_NAME */
    const int flags = ALIGN_LEFT | VALIGN_MIDDLE;
    int x, w1;

    SetFont(font, BLACK);
    if (!color_screen()) {
        DrawTextRect(r->x, r->y, r->w, r->h, STORYBACK_NAME, ALIGN_CENTER | VALIGN_MIDDLE);
        return;
    }
    w1 = StringWidth(first);
    x = r->x + (r->w - w1 - StringWidth(second)) / 2;
    SetFont(font, screen_color(BRAND_DARK));
    DrawTextRect(x, r->y, r->x + r->w - x, r->h, first, flags);
    SetFont(font, screen_color(BRAND_LIGHT));
    DrawTextRect(x + w1, r->y, r->x + r->w - x - w1, r->h, second, flags);
}

/* Places the header buttons for the current view, packed with no gaps:
 *   LIST: [home] StoryBack [refresh][menu]
 *   BOOK: [back] StoryBack [menu]
 * A button that the view does not show gets an empty rect (never hit). */
static void layout_header(recap_screen *s)
{
    const recap_rect *h = &s->header;
    const recap_rect none = recap_rect_make(0, 0, 0, 0);
    const int bw = px(s, ICON_BTN), list = s->view == VIEW_LIST;
    const recap_rect first = recap_rect_make(0, h->y, bw, h->h);

    s->home_button = list ? first : none;
    s->back_button = list ? none : first;
    s->menu_button = recap_rect_make(s->screen_w - bw, h->y, bw, h->h);
    s->refresh_button = list ? recap_rect_make(s->screen_w - 2 * bw, h->y, bw, h->h) : none;
}

/* App header (see layout_header), with a rule below. The title stays centered
 * on the screen, clear of the wider of the two button groups. */
static void draw_header(recap_screen *s)
{
    const recap_rect *h = &s->header;
    const recap_rect *buttons[] = {&s->back_button, &s->home_button, &s->refresh_button, &s->menu_button};
    ibitmap *icons[] = {s->icon_back, s->icon_home, s->icon_refresh, s->icon_menu};
    int left, right, side;
    size_t i;

    layout_header(s);
    for (i = 0; i < sizeof buttons / sizeof buttons[0]; i++)
        if (buttons[i]->w > 0) recap_draw_icon(icons[i], buttons[i]);
    left = s->home_button.w + s->back_button.w; /* one of them, at the left edge */
    right = s->screen_w - (s->refresh_button.w > 0 ? s->refresh_button.x : s->menu_button.x);
    side = left > right ? left : right;
    SetFont(s->header_font, BLACK); /* black on every screen: only the start screen has the colour name */
    DrawTextRect(side, h->y, h->w - 2 * side, h->h, STORYBACK_NAME, ALIGN_CENTER | VALIGN_MIDDLE);
    FillArea(0, h->y + h->h - 1, s->screen_w, 1, BLACK); /* 1 px, like the status bar's */
}

static void clear_screen(recap_screen *s)
{
    s->pressed.w = 0; /* repainted: no inverted icon left to put back */
    ClearScreen();
    FillArea(0, 0, s->screen_w, s->screen_h, WHITE);
}

/* Start screen, like an app being launched: the logo and the app name
 * centered on one row, and below it what is being done. The logo is drawn at
 * its own size (the embedded one closest to LOGO), so it stays sharp. */
static void draw_splash(recap_screen *s, const char *msg)
{
    const int lw = s->logo ? s->logo->width : 0, lh = s->logo ? s->logo->height : px(s, SPLASH_FONT);
    const int gap = s->logo ? px(s, LOGO_GAP) : 0, m = px(s, RECAP_MARGIN);
    recap_rect name;
    int tw, x, y;

    SetFont(s->splash_font, BLACK);
    tw = StringWidth(STORYBACK_NAME);
    x = (s->screen_w - lw - gap - tw) / 2;
    y = (s->screen_h - lh) / 2;
    if (s->logo) DrawBitmap(x, y, s->logo);
    name = recap_rect_make(x + lw + gap, y, tw, lh);
    draw_app_name(&name, s->splash_font);
    SetFont(s->body_font, DGRAY);
    DrawTextRect(m, y + lh + px(s, 48), s->screen_w - 2 * m, px(s, 80), msg, ALIGN_CENTER | VALIGN_TOP);
}

/* While the list is loaded from scratch (entering the app) this is the start
 * screen; otherwise the header with the message below it. */
void recap_busy(recap_screen *s, const char *msg)
{
    /* Nothing of ours on screen yet (the launcher or another app was): clean it. */
    const int full = s->needs_full;
    const int m = px(s, RECAP_MARGIN);

    s->needs_full = 0;
    s->busy = msg;
    clear_screen(s);
    if (!s->list_loaded) {
        draw_splash(s, msg);
    } else {
        draw_header(s);
        SetFont(s->title_font, BLACK);
        DrawTextRect(m, s->screen_h / 3, s->screen_w - 2 * m, px(s, 240), msg, ALIGN_CENTER | VALIGN_MIDDLE);
    }
    DrawPanel(NULL, "", NULL, -1);
    if (full) FullUpdate();
    else SoftUpdate();
}

/* ---------- main draw ---------- */

/* A notice left by recap_notice(), once nothing of ours covers the screen.
 * Message() closes by itself. */
static void show_pending_notice(recap_screen *s)
{
    if (!s->notice_pending || !recap_screen_is_ours(s)) return;
    s->notice_pending = 0;
    Message(s->notice_icon, s->notice_title, s->notice_text, 5000);
}

void recap_redraw(recap_screen *s, int full)
{
    clear_screen(s);
    draw_header(s);
    switch (s->view) {
        case VIEW_LIST: recap_list_draw(s); break;
        case VIEW_BOOK: recap_book_draw(s); break;
    }
    DrawPanel(NULL, "", NULL, -1); /* firmware status bar: clock, battery, Wi-Fi */
    if (full || s->needs_full)
        FullUpdate();
    else
        SoftUpdate();
    s->needs_full = 0;
    show_pending_notice(s);
}

int recap_screen_is_ours(const recap_screen *s)
{
    return !s->modal && !s->busy && !s->in_background;
}

/* Dialog() and OpenMenu() callbacks carry no context; the app has one screen,
 * and one dialog or menu is open at a time. */
static recap_screen *g_modal_screen;
static recap_dialog_fn g_dialog_handler;
static recap_menu_fn g_menu_handler;

static void dialog_closed(int button)
{
    recap_screen *s = g_modal_screen;
    const recap_dialog_fn handler = g_dialog_handler; /* it may open another dialog */
    if (!s) return;
    s->modal = 0;
    if (handler) handler(s, button);
    else recap_redraw(s, 0);
}

void recap_dialog(recap_screen *s, int icon, const char *title, const char *text, const char *button1,
                  const char *button2, recap_dialog_fn handler)
{
    g_modal_screen = s;
    g_dialog_handler = handler;
    s->modal = 1;
    Dialog(icon, title, text, button1, button2, dialog_closed);
}

static void menu_closed(int index)
{
    recap_screen *s = g_modal_screen;
    if (!s) return;
    s->modal = 0;
    g_menu_handler(s, index);
}

void recap_menu(recap_screen *s, imenu *menu, int x, int y, recap_menu_fn handler)
{
    g_modal_screen = s;
    g_menu_handler = handler;
    s->modal = 1;
    OpenMenu(menu, 0, x, y, menu_closed);
}

void recap_notice(recap_screen *s, int icon, const char *title, const char *text)
{
    s->notice_icon = icon;
    snprintf(s->notice_title, sizeof s->notice_title, "%s", title);
    snprintf(s->notice_text, sizeof s->notice_text, "%s", text);
    s->notice_pending = 1;
    /* Otherwise the next repaint of ours (after the dialog, back in front) shows it. */
    if (recap_screen_is_ours(s)) recap_redraw(s, 0);
}

void recap_finish(recap_screen *s)
{
    s->busy = NULL;
    recap_redraw(s, 0);
}

/* ---------- lifecycle ---------- */

void recap_screen_init(recap_screen *s)
{
    const char *family = iv_get_default_font(FONT_FAMILY);
    const char *bold = iv_get_default_font(FONT_BOLD);

    memset(s, 0, sizeof *s);
    s->selected = -1;
    s->needs_full = 1; /* the launcher is on screen */
    /* Follow the reader's dark mode like the firmware's own apps: the firmware
     * then inverts the whole screen (backgrounds, text, theme icons). Only the
     * covers need care, see recap_draw_cover(). */
    IvSetAppCapability(IvGetAppCapability() | APP_CAPABILITY_SUPPORT_SCREEN_INVERSION);
    SetPanelType(PANEL_ENABLED);
    s->screen_w = ScreenWidth();
    /* Shorter side of the whole screen, so the scale does not depend on the
     * status bar or on the orientation. */
    s->scale = ScreenWidth() < ScreenHeight() ? ScreenWidth() : ScreenHeight();
    /* With the status bar enabled the firmware already shifts the drawing area
     * below it: y = 0 is the first row under the bar, and the visible height is
     * ScreenHeight() minus the bar (BetterStats does the same). Adding the bar
     * height again leaves a blank band on top and cuts the footer off. */
    s->screen_h = ScreenHeight() - PanelHeight();
    s->header_font = OpenFont(bold, px(s, 42), 1);
    s->title_font = OpenFont(bold, px(s, 38), 1);
    s->heading_font = OpenFont(bold, px(s, 32), 1);
    s->body_font = OpenFont(family, px(s, 30), 1);
    s->small_font = OpenFont(family, px(s, 26), 1);
    s->button_font = OpenFont(bold, px(s, 32), 1);
    s->splash_font = OpenFont(bold, px(s, SPLASH_FONT), 1);
    s->logo = recap_app_logo(px(s, LOGO));
    s->icon_home = theme_icon("home");
    s->icon_menu = theme_icon("bw_menu_open_b"); /* full-size bars; "ci_menu" is half as big */
    s->icon_refresh = theme_icon("refresh");
    s->icon_back = theme_icon("back");
    s->icon_row = mirrored_icon(s->icon_back);
    /* Small thin chevrons for paging; the list's "^" and "v" are the same "<"
     * turned, so the four arrows match. */
    s->icon_prev = theme_icon("desktop_arrow_left_outline");
    s->icon_next = theme_icon("desktop_arrow_right_outline");
    s->icon_up = rotated_icon(s->icon_prev, 0);
    s->icon_down = rotated_icon(s->icon_prev, 1);

    s->header = recap_rect_make(0, 0, s->screen_w, px(s, HEADER_H));
    layout_header(s); /* button rects follow the view; redone on every draw */
    /* Breathing room between the header rule and the screen content. */
    s->content_top = s->header.y + s->header.h + px(s, 17);
    recap_list_layout(s);
    recap_book_layout(s);

    pbr_http_curl_global_init();
    recap_migrate_legacy_data();
    pbr_i18n_init(RECAP_CONFIG_FILE, RECAP_FIRMWARE_CONFIG);
    recap_register_launcher();
    /* A previous launch may already have verified the same position. */
    pbr_recap_session_load(&s->session, RECAP_CACHE_FILE);
}

void recap_screen_show(recap_screen *s)
{
    if (s->busy) return;
    if (!s->list_loaded) recap_list_load(s);
    recap_redraw(s, 0);
}

void recap_screen_inversion_changed(recap_screen *s)
{
    s->needs_full = 1; /* every pixel changes: a flash leaves no ghost */
    recap_screen_show(s);
}

void recap_screen_background(recap_screen *s)
{
    s->in_background = 1;
    s->needs_full = 1; /* another app takes the screen */
}

/* The books in progress are exactly the ones loaded: nothing was read, opened
 * or finished meanwhile. Asked to a fresh copy of the library, without the
 * busy screen and covers of a full reload. */
static int list_unchanged(const recap_screen *s)
{
    static PbrBookPosition now[RECAP_MAX_BOOKS]; /* ~80 KB: not on the stack */
    size_t count = 0;
    if (!s->list_loaded || s->list_error[0]) return 0;
    if (pbr_position_recent(RECAP_FIRMWARE_DB, RECAP_TMP_DIR, now, RECAP_MAX_BOOKS, &count) != PBR_POS_OK) return 0;
    /* Same query as the list: unchanged rows are filled byte for byte alike. */
    return count == (size_t)s->book_count && memcmp(now, s->books, count * sizeof now[0]) == 0;
}

/* The firmware keeps the app running while something else is in front (the
 * status bar pulled down, its Wi-Fi window, another app) and then brings it
 * back. If no book was read or opened meanwhile, everything stays as it was;
 * otherwise the app starts over from a freshly loaded list. */
void recap_screen_foreground(recap_screen *s)
{
    if (!s->in_background || s->busy) return; /* not back from elsewhere (first start) */
    s->in_background = 0;
    if (list_unchanged(s)) {
        if (recap_screen_is_ours(s)) recap_redraw(s, 0); /* else the dialog repaints when it closes */
        return;
    }
    recap_book_free_cover(s);
    s->view = VIEW_LIST;
    s->list_loaded = 0;
    recap_screen_show(s);
}

/* ---------- navigation ---------- */

static void go_to_list(recap_screen *s)
{
    recap_book_free_cover(s);
    s->view = VIEW_LIST;
    recap_screen_show(s); /* loads the list first when it is not loaded */
}

/* Closing is so quick that a touched icon (home on the list) would never get
 * to show it was pressed: wait until its inverted disc is on screen. It is
 * not put back, the app is leaving. */
static void leave_now(recap_screen *s)
{
    if (s->pressed.w > 0) {
        WaitForUpdateComplete();
        s->pressed.w = 0;
    }
    CloseApp();
}

static void exit_confirmed(recap_screen *s, int button)
{
    if (button == 1) leave_now(s);
    else recap_redraw(s, 0);
}

/* Closing ends the process, and a recap still being created with it: ask first. */
static void close_app(recap_screen *s)
{
    if (s->job_active) {
        recap_unpress(s);
        recap_dialog(s, ICON_QUESTION, pbr_tr(PBR_S_JOB_BUSY_TITLE), pbr_tr(PBR_S_JOB_EXIT_BODY),
                     pbr_tr(PBR_S_BTN_LEAVE), pbr_tr(PBR_S_BTN_CANCEL), exit_confirmed);
        return;
    }
    leave_now(s);
}

static void go_back(recap_screen *s)
{
    if (s->view == VIEW_LIST) close_app(s);
    else go_to_list(s);
}

/* Next/previous: scrolls the list, or turns the recap page. */
static int page_move(recap_screen *s, int forward)
{
    return s->view == VIEW_LIST ? recap_list_scroll(s, forward) : recap_book_turn(s, forward);
}

/* ---------- touch feedback ----------
 * While a finger is on an icon button, a disc around the icon (as wide as the
 * theme's icon cell, padding included) is shown inverted: a white glyph on a
 * black circle, with a fast e-ink update. The pixels on screen are inverted, so
 * it works with any theme icon. The action runs on release; when it repaints
 * the screen the inversion is simply gone, otherwise recap_unpress() puts it
 * back. */

/* Inverts the disc inscribed in `r`, one pixel row at a time. Inverting twice
 * restores every grey level. */
static void invert_disc(const recap_rect *r)
{
    const int d = r->w < r->h ? r->w : r->h;
    const int x0 = r->x + (r->w - d) / 2, y0 = r->y + (r->h - d) / 2;
    int row;
    for (row = 0; row < d; row++) {
        /* Chord at the middle of this row; dy2 is twice its distance to the center. */
        const int dy2 = 2 * row + 1 - d;
        const int w = (int)(sqrt((double)d * d - (double)dy2 * dy2) + 0.5);
        if (w > 0) InvertArea(x0 + (d - w) / 2, y0 + row, w, 1);
    }
}

/* The icon button under (x, y) that is drawn on screen now; NULL if none.
 * *square tells a square list button (inverted whole) from an icon (a disc). */
static const ibitmap *icon_button_at(recap_screen *s, int x, int y, recap_rect *area, int *square)
{
    const recap_rect *buttons[] = {&s->back_button, &s->home_button, &s->refresh_button, &s->menu_button,
                                   &s->footer_prev, &s->footer_next, &s->list_up, &s->list_down};
    const ibitmap *icons[] = {s->icon_back, s->icon_home, s->icon_refresh, s->icon_menu,
                              s->icon_prev, s->icon_next, s->icon_up, s->icon_down};
    const int list = s->view == VIEW_LIST;
    size_t i;

    layout_header(s);
    for (i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        if (!icons[i] || buttons[i]->w <= 0 || !recap_in_rect(buttons[i], x, y)) continue;
        /* Arrows are drawn only when there is somewhere to go that way. */
        if (buttons[i] == &s->footer_prev && !recap_book_can_turn(s, 0)) continue;
        if (buttons[i] == &s->footer_next && !recap_book_can_turn(s, 1)) continue;
        if (buttons[i] == &s->list_up && !(list && recap_list_can_scroll(s, 0))) continue;
        if (buttons[i] == &s->list_down && !(list && recap_list_can_scroll(s, 1))) continue;
        /* The square list buttons light up whole; the others, around their icon. */
        *square = buttons[i] == &s->list_up || buttons[i] == &s->list_down;
        *area = *square ? *buttons[i] : icon_area(icons[i], buttons[i]);
        return icons[i];
    }
    return NULL;
}

static void invert_pressed(const recap_rect *r, int square)
{
    if (square) InvertArea(r->x, r->y, r->w, r->h);
    else invert_disc(r);
}

void recap_unpress(recap_screen *s)
{
    const recap_rect r = s->pressed;
    if (r.w <= 0) return;
    s->pressed.w = 0;
    invert_pressed(&r, s->pressed_square);
    PartialUpdate(r.x, r.y, r.w, r.h);
}

int recap_screen_pointer_down(recap_screen *s, int x, int y)
{
    recap_rect r;
    int square;
    if (s->busy) return 1;
    recap_unpress(s); /* a release we never got */
    if (!icon_button_at(s, x, y, &r, &square)) return 0;
    s->pressed = r;
    s->pressed_square = square;
    invert_pressed(&r, square);
    DynamicUpdate(r.x, r.y, r.w, r.h);
    return 1;
}

/* ---------- input ---------- */

static int tap(recap_screen *s, int x, int y)
{
    /* Header. Home is only on the list (the app's start screen) and closes the
     * app; the book screen goes back to the list with back. */
    if (recap_in_rect(&s->home_button, x, y)) {
        close_app(s);
        return 1;
    }
    if (recap_in_rect(&s->back_button, x, y)) {
        go_back(s);
        return 1;
    }
    switch (s->view) {
        case VIEW_LIST: return recap_list_tap(s, x, y);
        case VIEW_BOOK: return recap_book_tap(s, x, y);
    }
    return 0;
}

int recap_screen_pointer_up(recap_screen *s, int x, int y)
{
    int handled;
    if (s->busy) return 1;
    layout_header(s); /* hit-test the buttons the current view shows */
    if (recap_in_rect(&s->menu_button, x, y)) {
        recap_open_menu(s); /* its icon stays inverted until the menu closes */
        return 1;
    }
    handled = tap(s, x, y);
    recap_unpress(s); /* the tap did not repaint the screen (or missed the icon) */
    return handled;
}

int recap_screen_key_up(recap_screen *s, int key)
{
    if (s->busy) return 1;
    switch (key) {
        case IV_KEY_BACK: go_back(s); return 1;
        case IV_KEY_HOME: close_app(s); return 1;
        case IV_KEY_MENU: recap_open_menu(s); return 1;
        case IV_KEY_NEXT:
        case IV_KEY_RIGHT:
        case IV_KEY_DOWN: return page_move(s, 1);
        case IV_KEY_PREV:
        case IV_KEY_LEFT:
        case IV_KEY_UP: return page_move(s, 0);
        case IV_KEY_OK:
            /* Create, retry, or update an earlier recap. */
            if (s->view == VIEW_BOOK && (s->state != RECAP_READY || !s->saved_info.current)) {
                recap_create(s);
                return 1;
            }
            return 0;
        default: return 0;
    }
}

void recap_screen_destroy(recap_screen *s)
{
    ifont **fonts[] = {&s->header_font, &s->title_font, &s->heading_font, &s->body_font, &s->small_font,
                       &s->button_font, &s->splash_font};
    size_t i;
    recap_list_free_thumbs(s);
    recap_book_free_cover(s);
    free(s->logo);
    s->logo = NULL;
    free(s->icon_row); /* our mirrored and rotated copies */
    free(s->icon_up);
    free(s->icon_down);
    /* Theme bitmaps belong to InkView: drop them without freeing. */
    s->icon_home = s->icon_menu = s->icon_refresh = s->icon_back = s->icon_prev = s->icon_next = NULL;
    s->icon_row = s->icon_up = s->icon_down = NULL;
    for (i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
        if (*fonts[i]) CloseFont(*fonts[i]);
        *fonts[i] = NULL;
    }
    /* A recap worker may still be inside libcurl: the process ends anyway. */
    if (!s->job_active) pbr_http_curl_global_cleanup();
}
