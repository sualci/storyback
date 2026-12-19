/* StoryBack UI: views, drawing, navigation and input dispatch. Recap layout is
 * in recap_layout.c, actions (verification, AI call, logs) in recap_actions.c
 * and the header menu in recap_menu.c. */
#include "ui/inkview/recap_screen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai/pbr_http_curl.h"
#include "app/pbr_recap_store.h"
#include "common/pbr_version.h"
#include "ui/inkview/recap_internal.h"

/* Sizes in design pixels (a 1072 px wide screen), always passed through px(). */
#define MARGIN 28
#define ICON_BTN 96      /* touch width of a header icon button */
#define FOOTER_H 72
#define ROW_H 230        /* one book in the list (minimum; rows grow to fill the page) */
#define ROW_PAD 8        /* list row: above and below its text */
#define ROW_AUTHOR_H 30  /* list row: author line, right below the title */
#define ROW_GAP 24       /* list row: space between the author and the progress bar */
#define ROW_BAR_H 32     /* list row: progress bar and its % */
#define ROW_SAVED_GAP 12 /* list row: space between the progress bar and "Recap saved" */
#define ROW_SAVED_H 32   /* list row: "Recap saved" */
#define CHEVRON_W 56     /* ">" at the end of each list row */
#define PEEK_TENTHS 4    /* list: tenths of the next row shown at the bottom, so more books clearly follow */
#define SCROLL_D 104     /* list: side of the square "^" / "v" buttons in the bottom corners */
#define THUMB_W 136
#define THUMB_H 196
#define STRIP_H 270      /* book data strip */
#define STRIP_PAD 16
#define COVER_W 160
#define BUTTON_H 110
#define LOGO 122         /* start screen: logo size, the largest embedded launcher icon */
#define LOGO_GAP 24      /* start screen: between the logo and the app name */
#define SPLASH_FONT 64

/* ---------- helpers ---------- */

static int in_rect(const recap_rect *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static recap_rect make_rect(int x, int y, int w, int h)
{
    recap_rect r;
    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;
    return r;
}

static void date_string(long long t, char *buf, size_t n)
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

static const char *book_author(const PbrBookPosition *b)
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

static int px(const recap_screen *s, int n)
{
    return recap_px(s, n);
}

/* Where draw_icon() puts `icon` in `r`: centered, cropped to `r`. */
static recap_rect icon_area(const ibitmap *icon, const recap_rect *r)
{
    const int bw = icon->width < r->w ? icon->width : r->w;
    const int bh = icon->height < r->h ? icon->height : r->h;
    return make_rect(r->x + (r->w - bw) / 2, r->y + (r->h - bh) / 2, bw, bh);
}

/* Draws `icon` centered in `r`. An icon larger than `r` (theme icons carry
 * white padding around the glyph) is cropped to its centered part, never
 * scaled, so its thin strokes stay sharp on e-ink. */
static void draw_icon(const ibitmap *icon, const recap_rect *r)
{
    recap_rect a;
    if (!icon) return;
    a = icon_area(icon, r);
    DrawBitmapArea(a.x, a.y, icon, (icon->width - a.w) / 2, (icon->height - a.h) / 2, a.w, a.h);
}

static void draw_button(const recap_screen *s, const recap_rect *r, ifont *font, const char *label, int filled)
{
    const int pad = px(s, 8);
    FillArea(r->x, r->y, r->w, r->h, filled ? BLACK : WHITE);
    DrawRect(r->x, r->y, r->w, r->h, BLACK);
    if (!filled) DrawRect(r->x + 1, r->y + 1, r->w - 2, r->h - 2, BLACK);
    SetFont(font, filled ? WHITE : BLACK);
    DrawTextRect(r->x + pad, r->y, r->w - 2 * pad, r->h, label, ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
}

static void draw_progress(int x, int y, int w, int h, int percent)
{
    DrawRect(x, y, w, h, BLACK);
    if (percent > 0) FillArea(x + 2, y + 2, (w - 4) * percent / 100, h - 4, DGRAY);
}

/* A book title in the current font, as many lines as fit in `max_h`. Returns
 * the height it took, so the author can go right below its last line. */
static int draw_title(int x, int y, int w, int max_h, const char *title)
{
    const int flags = ALIGN_LEFT | VALIGN_TOP | DOTS;
    int h = TextRectHeight(w, title, flags);
    if (h > max_h) h = max_h;
    DrawTextRect(x, y, w, h, title, flags);
    return h;
}

/* Returns the y just below the drawn cover (or placeholder). */
static int draw_cover(const recap_screen *s, const ibitmap *bm, int x, int y, int w, int h, ifont *font,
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
 * in colour on the start screen. 0
 * on black-and-white ones, which stay as they were. InkView has no "is
 * colour" call, so this goes by the screen canvas: 24/32 bits per pixel on
 * colour screens, 8 on grey ones. No canvas counts as grey. */
static int color_screen(void)
{
    const icanvas *c = GetCanvas();
    return c && c->depth >= 24;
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
    const recap_rect none = make_rect(0, 0, 0, 0);
    const int bw = px(s, ICON_BTN), list = s->view == VIEW_LIST;
    const recap_rect first = make_rect(0, h->y, bw, h->h);

    s->home_button = list ? first : none;
    s->back_button = list ? none : first;
    s->menu_button = make_rect(s->screen_w - bw, h->y, bw, h->h);
    s->refresh_button = list ? make_rect(s->screen_w - 2 * bw, h->y, bw, h->h) : none;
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
        if (buttons[i]->w > 0) draw_icon(icons[i], buttons[i]);
    left = s->home_button.w + s->back_button.w; /* one of them, at the left edge */
    right = s->screen_w - (s->refresh_button.w > 0 ? s->refresh_button.x : s->menu_button.x);
    side = left > right ? left : right;
    SetFont(s->header_font, BLACK); /* black on every screen: only the start screen has the colour name */
    DrawTextRect(side, h->y, h->w - 2 * side, h->h, STORYBACK_NAME, ALIGN_CENTER | VALIGN_MIDDLE);
    FillArea(0, h->y + h->h - 1, s->screen_w, 1, BLACK); /* 1 px, like the status bar's */
}

/* Footer of the recap: [<]  label  [>]; arrows only when there is somewhere
 * to go. Nothing when everything fits in one page. */
static void draw_pager(recap_screen *s, int page, int pages, const char *line)
{
    if (pages <= 1) return;
    if (page > 0) draw_icon(s->icon_prev, &s->footer_prev);
    if (page + 1 < pages) draw_icon(s->icon_next, &s->footer_next);
    SetFont(s->body_font, BLACK);
    DrawTextRect(s->footer_mid.x, s->footer_mid.y, s->footer_mid.w, s->footer_mid.h, line,
                 ALIGN_CENTER | VALIGN_MIDDLE);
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
    const int gap = s->logo ? px(s, LOGO_GAP) : 0, m = px(s, MARGIN);
    recap_rect name;
    int tw, x, y;

    SetFont(s->splash_font, BLACK);
    tw = StringWidth(STORYBACK_NAME);
    x = (s->screen_w - lw - gap - tw) / 2;
    y = (s->screen_h - lh) / 2;
    if (s->logo) DrawBitmap(x, y, s->logo);
    name = make_rect(x + lw + gap, y, tw, lh);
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

    s->needs_full = 0;
    s->busy = msg;
    clear_screen(s);
    if (!s->list_loaded) {
        draw_splash(s, msg);
    } else {
        draw_header(s);
        SetFont(s->title_font, BLACK);
        DrawTextRect(px(s, MARGIN), s->screen_h / 3, s->screen_w - 2 * px(s, MARGIN), px(s, 240), msg,
                     ALIGN_CENTER | VALIGN_MIDDLE);
    }
    DrawPanel(NULL, "", NULL, -1);
    if (full) FullUpdate();
    else SoftUpdate();
}

/* ---------- LIST ---------- */

/* The list scrolls vertically, rows_per_page full rows at a time (the book
 * peeking at the bottom becomes the first one); at the end it stops with the
 * last book on the last full row. */
static int list_max_first(const recap_screen *s)
{
    return s->book_count > s->rows_per_page ? s->book_count - s->rows_per_page : 0;
}

static int list_can_scroll(const recap_screen *s, int down)
{
    return down ? s->list_first < list_max_first(s) : s->list_first > 0;
}

/* One past the last book on screen: the full rows and the one peeking below. */
static int list_shown_end(const recap_screen *s)
{
    const int end = s->list_first + s->rows_per_page + 1;
    return end < s->book_count ? end : s->book_count;
}

/* Firmware cover extraction (same engine as the library view); freed with
 * free(). RGB24 on colour screens, 8-bit grey as before on the others. */
static ibitmap *load_cover(const char *path, int w, int h)
{
    if (color_screen()) return GetBookCoverEx(path, w, h, kFmtRGB24);
    return GetBookCover(path, w, h);
}

static void load_visible_thumbs(recap_screen *s)
{
    int i;
    for (i = s->list_first; i < list_shown_end(s); i++) {
        if (s->thumb_tried[i]) continue;
        s->thumb_tried[i] = 1;
        s->thumbs[i] = load_cover(s->books[i].path, px(s, THUMB_W), px(s, THUMB_H));
    }
}

static void free_thumbs(recap_screen *s)
{
    int i;
    for (i = 0; i < RECAP_MAX_BOOKS; i++) {
        free(s->thumbs[i]);
        s->thumbs[i] = NULL;
        s->thumb_tried[i] = 0;
    }
}

static void free_cover(recap_screen *s)
{
    free(s->cover);
    s->cover = NULL;
}

void recap_refresh_saved_flags(recap_screen *s)
{
    int i;
    for (i = 0; i < s->book_count; i++)
        s->saved[i] = pbr_recap_store_load(RECAP_STORE_DIR, &s->books[i], NULL, 0, NULL);
    /* The shown recap (current or earlier) was deleted: back to "no recap". */
    if (s->view == VIEW_BOOK && s->state == RECAP_READY && recap_selected_book(s) &&
        !pbr_recap_store_load_latest(RECAP_STORE_DIR, recap_selected_book(s), NULL, 0, NULL))
        s->state = RECAP_NONE;
}

/* Saved recaps looked at on each list load, to drop those of books that were
 * finished or removed from the reader. */
#define RECAP_PRUNE_MAX 256

static void load_list(recap_screen *s)
{
    long ids[RECAP_PRUNE_MAX];
    PbrBookState states[RECAP_PRUNE_MAX];
    size_t count = 0, nids;
    PbrPosStatus ps;

    recap_busy(s, pbr_tr(PBR_S_BUSY_LOOKING));
    free_thumbs(s);
    memset(s->books, 0, sizeof s->books);
    nids = pbr_recap_store_ids(RECAP_STORE_DIR, ids, RECAP_PRUNE_MAX);
    ps = pbr_position_recent_states(RECAP_FIRMWARE_DB, RECAP_TMP_DIR, s->books, RECAP_MAX_BOOKS, &count, ids,
                                    states, nids);
    s->book_count = (int)count;
    s->list_first = 0;
    s->list_error[0] = 0;
    if (ps != PBR_POS_OK)
        snprintf(s->list_error, sizeof s->list_error,
                 pbr_tr(PBR_S_LIBRARY_ERROR), pbr_position_status_string(ps));
    else
        pbr_recap_store_prune(RECAP_STORE_DIR, ids, states, nids);
    recap_refresh_saved_flags(s);
    if (s->book_count) {
        recap_busy(s, pbr_tr(PBR_S_BUSY_COVERS));
        load_visible_thumbs(s);
    }
    s->list_loaded = 1;
    s->busy = NULL;
}

/* Square button floating over the list: a white veil that lets the list show
 * through (3 of every 4 pixels white; e-ink has no alpha), a grey border and
 * the arrow. Only the arrow's dark pixels are drawn, so its white padding does
 * not cover the list. Without the arrow (not in the theme) nothing is drawn;
 * the keys still scroll. */
static void draw_float_button(const recap_screen *s, const recap_rect *r, const ibitmap *icon)
{
    const int line = px(s, 3) > 2 ? px(s, 3) : 2;
    int x, y, ox, oy;

    if (!icon) return; /* 8-bit, see rotated_icon() */
    ox = r->x + (r->w - icon->width) / 2;
    oy = r->y + (r->h - icon->height) / 2;
    FillArea(r->x, r->y, r->w, line, DGRAY);
    FillArea(r->x, r->y + r->h - line, r->w, line, DGRAY);
    FillArea(r->x, r->y + line, line, r->h - 2 * line, DGRAY);
    FillArea(r->x + r->w - line, r->y + line, line, r->h - 2 * line, DGRAY);
    for (y = line; y < r->h - line; y++)
        for (x = line; x < r->w - line; x++)
            if ((x | y) & 1) DrawPixel(r->x + x, r->y + y, WHITE);
    for (y = 0; y < icon->height; y++)
        for (x = 0; x < icon->width; x++) {
            const int v = icon->data[y * icon->scanline + x], X = ox + x, Y = oy + y;
            if (v < 160 && X >= r->x + line && X < r->x + r->w - line && Y >= r->y + line &&
                Y < r->y + r->h - line)
                DrawPixel(X, Y, v * 0x010101);
        }
}

/* One book per row: cover, then
 *   [title]            larger, up to two lines
 *   [author]           right below it
 *   (space)
 *   [progress] NN %
 *   (space)
 *   [Recap saved]      if there is one, its baseline on the cover's bottom
 *                      edge (lower if the lines above need the room)
 * and a ">" at the end. Below the full rows the top of the next book peeks
 * out (the screen cuts it), and square see-through buttons float in the
 * bottom corners ("^" left, "v" right) when the list can scroll that way. */
static void draw_list(recap_screen *s)
{
    const int m = px(s, MARGIN), chev_w = px(s, CHEVRON_W), thumb_w = px(s, THUMB_W);
    const int tx = m + thumb_w + px(s, 28), tw = s->screen_w - tx - m - chev_w;
    const int bar_w = tw - px(s, 130) > px(s, 420) ? px(s, 420) : tw - px(s, 130);
    const int author_h = px(s, ROW_AUTHOR_H), gap = px(s, ROW_GAP), bar_h = px(s, ROW_BAR_H);
    const int pad = px(s, ROW_PAD), saved_gap = px(s, ROW_SAVED_GAP), saved_h = px(s, ROW_SAVED_H);
    /* Spare height of the page, split above and below the row content. */
    const int spare = (s->row_h - px(s, ROW_H)) / 2;
    /* Room left for the title once the lines below it fit in a row; a long
     * title may also take the spare height below the content. */
    const int title_max =
        px(s, ROW_H) + spare - 2 * pad - author_h - gap - bar_h - saved_gap - saved_h;
    const int flags = ALIGN_LEFT | VALIGN_TOP | DOTS;
    int i, y = s->list_top;
    char line[16];

    if (s->book_count == 0) {
        SetFont(s->body_font, BLACK);
        DrawTextRect(m + px(s, 20), y + px(s, 80), s->screen_w - 2 * m - px(s, 40), px(s, 500),
                     s->list_error[0] ? s->list_error : pbr_tr(PBR_S_LIST_EMPTY),
                     ALIGN_CENTER | VALIGN_TOP);
    }
    for (i = s->list_first; i < list_shown_end(s); i++, y += s->row_h) {
        const PbrBookPosition *b = &s->books[i];
        const int pct = pbr_position_percent(b);
        recap_rect chev = make_rect(s->screen_w - m - chev_w, y, chev_w, s->row_h - 2);
        const int creating = recap_job_for(s, b->book_id);
        int ty = y + pad + spare, cover_bottom;

        draw_icon(s->icon_row, &chev); /* ">" : tap the row to open the book */
        cover_bottom = draw_cover(s, s->thumbs[i], m, y + (s->row_h - px(s, THUMB_H)) / 2, thumb_w,
                                  px(s, THUMB_H), s->small_font, recap_book_title(b));
        SetFont(s->title_font, BLACK);
        ty += draw_title(tx, ty, tw, title_max, recap_book_title(b));
        SetFont(s->small_font, DGRAY);
        DrawTextRect(tx, ty, tw, author_h, book_author(b), flags);
        ty += author_h + gap;
        if (pct >= 0) {
            draw_progress(tx, ty + (bar_h - px(s, 20)) / 2, bar_w, px(s, 20), pct);
            snprintf(line, sizeof line, "%d %%", pct);
            SetFont(s->body_font, BLACK);
            DrawTextRect(tx + bar_w + px(s, 16), ty, px(s, 120), bar_h, line, ALIGN_LEFT | VALIGN_MIDDLE);
            ty += bar_h + saved_gap;
        }
        /* A recap being created for this book, or one saved for its position. */
        if (creating || s->saved[i]) {
            const char *label = pbr_tr(creating ? PBR_S_LIST_CREATING : PBR_S_RECAP_SAVED);
            const ifont *f = s->body_font;
            /* Distance from the top of the line to the baseline; without
             * usable metrics, the bottom of the line meets the cover's edge. */
            const int base = f && f->baseline > 0 && f->baseline <= f->height ? f->baseline
                             : f && f->height > 0                             ? f->height
                                                                              : saved_h;
            const int line_h = f && f->height > saved_h ? f->height : saved_h;
            int sy = cover_bottom - base;
            if (sy < ty) sy = ty; /* never closer to the bar than saved_gap */
            SetFont(s->body_font, BLACK);
            DrawTextRect(tx, sy, tw, line_h, label, ALIGN_LEFT | VALIGN_TOP | DOTS);
        }
        FillArea(m, y + s->row_h - 2, s->screen_w - 2 * m, 1, LGRAY);
    }
    if (list_can_scroll(s, 0)) draw_float_button(s, &s->list_up, s->icon_up);
    if (list_can_scroll(s, 1)) draw_float_button(s, &s->list_down, s->icon_down);
}

/* The book under y, the one peeking at the bottom included; -1 if none. */
static int list_row_at(const recap_screen *s, int y)
{
    int row;
    if (y < s->list_top || y >= s->screen_h) return -1;
    row = s->list_first + (y - s->list_top) / s->row_h;
    return row < list_shown_end(s) ? row : -1;
}

/* "^" / "v": the full rows of one screen up or down. */
static int list_scroll(recap_screen *s, int down)
{
    int first = s->list_first + (down ? s->rows_per_page : -s->rows_per_page);
    if (first > list_max_first(s)) first = list_max_first(s);
    if (first < 0) first = 0;
    if (first != s->list_first) {
        s->list_first = first;
        load_visible_thumbs(s);
        recap_redraw(s, 0);
    }
    return 1;
}

/* ---------- BOOK ---------- */

static void open_book(recap_screen *s, int index)
{
    s->selected = index;
    free_cover(s);
    s->cover = load_cover(s->books[index].path, px(s, COVER_W), s->strip.h - 2 * px(s, STRIP_PAD));
    s->state = RECAP_NONE;
    s->page = s->page_count = 0;
    s->view = VIEW_BOOK;
    recap_load_saved(s);
}

static void draw_strip(recap_screen *s, const PbrBookPosition *b)
{
    const recap_rect *r = &s->strip;
    const int sp = px(s, STRIP_PAD), cover_w = px(s, COVER_W);
    int cx = r->x + sp, cy = r->y + sp, ch = r->h - 2 * sp;
    int tx = cx + cover_w + px(s, 24), tw = r->x + r->w - sp - tx, y = cy, pct = pbr_position_percent(b);
    char line[160], date[32];

    /* Progress, page and last read keep their place whatever the title's length. */
    const int rest_y = y + px(s, 134);

    DrawRect(r->x, r->y, r->w, r->h, DGRAY);
    draw_cover(s, s->cover, cx, cy, cover_w, ch, s->small_font, recap_book_title(b));
    SetFont(s->heading_font, BLACK);
    /* Up to two lines; the author goes right below the last one, as in the list. */
    y += draw_title(tx, y, tw, px(s, 84), recap_book_title(b));
    SetFont(s->small_font, DGRAY);
    DrawTextRect(tx, y, tw, px(s, 34), book_author(b), ALIGN_LEFT | VALIGN_TOP | DOTS);
    y = rest_y;
    if (pct >= 0) {
        int bar_w = tw - px(s, 120) > px(s, 360) ? px(s, 360) : tw - px(s, 120);
        draw_progress(tx, y + px(s, 6), bar_w, px(s, 18), pct);
        snprintf(line, sizeof line, "%d %%", pct);
        SetFont(s->body_font, BLACK);
        DrawTextRect(tx + bar_w + px(s, 14), y, px(s, 110), px(s, 32), line, ALIGN_LEFT | VALIGN_MIDDLE);
        y += px(s, 40);
        snprintf(line, sizeof line, pbr_tr(PBR_S_STRIP_PAGE), b->cpage + 1, b->npage);
        SetFont(s->small_font, BLACK);
        DrawTextRect(tx, y, tw, px(s, 32), line, ALIGN_LEFT | VALIGN_TOP);
        y += px(s, 34);
    }
    date_string(b->opentime, date, sizeof date);
    if (date[0]) {
        snprintf(line, sizeof line, pbr_tr(PBR_S_LAST_READ), date);
        SetFont(s->small_font, DGRAY);
        DrawTextRect(tx, y, tw, px(s, 32), line, ALIGN_LEFT | VALIGN_TOP | DOTS);
    }
}

/* Width for `label` (in the current font) plus `pad`, at most half the row. */
static int title_row_side_w(const recap_screen *s, const char *label, int pad)
{
    const int w = StringWidth(label) + pad;
    return w < s->recap_title_row.w / 2 ? w : s->recap_title_row.w / 2;
}

static void draw_recap_ready(recap_screen *s, const PbrBookPosition *b)
{
    const recap_rect *t = &s->recap_title_row;
    const PbrRecapStoreInfo *info = &s->saved_info;
    /* The page the recap reaches: the current one, or the one it was made at. */
    const long cpage = info->current ? b->cpage : info->cpage, npage = info->current ? b->npage : info->npage;
    int right_w = px(s, 240); /* the date, "Updating..." or the "Update recap" button */
    char line[96], date[32];
    recap_page nxt;

    if (cpage >= 0 && npage > 0)
        snprintf(line, sizeof line, pbr_tr(PBR_S_RECAP_UP_TO_PAGE), cpage + 1);
    else
        snprintf(line, sizeof line, "%s", pbr_tr(info->current ? PBR_S_RECAP_UP_TO_POS : PBR_S_RECAP_EARLIER));
    s->update_button = make_rect(0, 0, 0, 0);
    if (info->current) {
        date_string(info->created, date, sizeof date);
        if (date[0]) {
            SetFont(s->small_font, DGRAY);
            DrawTextRect(t->x + t->w - right_w, t->y, right_w, t->h, date, ALIGN_RIGHT | VALIGN_MIDDLE);
        }
    } else if (recap_job_for(s, b->book_id) && recap_job_cancellable(s)) {
        /* The new one is on its way: the earlier recap stays readable meanwhile,
         * and the update can be stopped. */
        SetFont(s->button_font, BLACK);
        right_w = title_row_side_w(s, pbr_tr(PBR_S_BTN_CANCEL_UPDATE), px(s, 48));
        s->cancel_button = make_rect(t->x + t->w - right_w, t->y, right_w, t->h);
        draw_button(s, &s->cancel_button, s->button_font, pbr_tr(PBR_S_BTN_CANCEL_UPDATE), 0);
    } else if (recap_job_for(s, b->book_id)) {
        /* Wi-Fi still connecting, or already cancelled and about to end. */
        const char *label = pbr_tr(pbr_recap_job_cancelled(&s->job) ? PBR_S_JOB_CANCELLING : PBR_S_JOB_UPDATING);
        SetFont(s->body_font, DGRAY);
        right_w = title_row_side_w(s, label, px(s, 8));
        DrawTextRect(t->x + t->w - right_w, t->y, right_w, t->h, label, ALIGN_RIGHT | VALIGN_MIDDLE | DOTS);
    } else {
        /* Read further since this recap: offer a new one for the current position. */
        SetFont(s->button_font, BLACK);
        right_w = title_row_side_w(s, pbr_tr(PBR_S_BTN_UPDATE_RECAP), px(s, 48));
        s->update_button = make_rect(t->x + t->w - right_w, t->y, right_w, t->h);
        draw_button(s, &s->update_button, s->button_font, pbr_tr(PBR_S_BTN_UPDATE_RECAP), 0);
    }
    SetFont(s->heading_font, BLACK);
    DrawTextRect(t->x, t->y, t->w - right_w - px(s, 16), t->h, line, ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
    FillArea(t->x, t->y + t->h + px(s, 4), t->w, 1, DGRAY);
    recap_layout_page(s, s->pages[s->page], &nxt);
    snprintf(line, sizeof line, pbr_tr(PBR_S_PAGE_OF), s->page + 1, s->page_count);
    draw_pager(s, s->page, s->page_count, line);
}

/* Where the text below the strip starts when there is no recap to show:
 * the explanation above "Create recap", or what the job is doing. */
static void prompt_origin(const recap_screen *s, int *x, int *y, int *w)
{
    *x = px(s, MARGIN + 40);
    *w = s->screen_w - 2 * *x;
    *y = s->strip.y + s->strip.h + px(s, 56);
}

/* No recap yet, or the last attempt failed: a short explanation and the
 * button that starts (or retries) the recap. */
static void draw_recap_prompt(recap_screen *s)
{
    const int flags = ALIGN_CENTER | VALIGN_TOP;
    int x, y, w, h;

    prompt_origin(s, &x, &y, &w);

    if (s->state == RECAP_ERROR) {
        SetFont(s->heading_font, BLACK);
        h = TextRectHeight(w, s->error_title, flags);
        DrawTextRect(x, y, w, h, s->error_title, flags);
        y += h + px(s, 24);
        SetFont(s->body_font, BLACK);
        h = TextRectHeight(w, s->error_hint, flags);
        DrawTextRect(x, y, w, h, s->error_hint, flags);
        y += h + px(s, 20);
        if (s->error_detail[0]) {
            SetFont(s->small_font, DGRAY);
            DrawTextRect(x, y, w, s->primary_button.y - px(s, 20) - y, s->error_detail, flags | DOTS);
        }
        draw_button(s, &s->primary_button, s->button_font, pbr_tr(PBR_S_BTN_TRY_AGAIN), 1);
        return;
    }
    SetFont(s->heading_font, BLACK);
    DrawTextRect(x, y, w, px(s, 50), pbr_tr(PBR_S_NO_RECAP_TITLE), flags);
    y += px(s, 76);
    SetFont(s->body_font, DGRAY);
    DrawTextRect(x, y, w, s->primary_button.y - px(s, 30) - y, pbr_tr(PBR_S_NO_RECAP_BODY), flags);
    draw_button(s, &s->primary_button, s->button_font, pbr_tr(PBR_S_BTN_CREATE_RECAP), 1);
}

/* The recap of this book is being created: what is being done, where the
 * "Create recap" text would be, and "Cancel" in place of its button. The app
 * stays usable meanwhile. */
static void draw_job_progress(recap_screen *s)
{
    const int flags = ALIGN_CENTER | VALIGN_TOP;
    const char *status = recap_job_status(s);
    int x, y, w, h;

    prompt_origin(s, &x, &y, &w);
    SetFont(s->heading_font, BLACK);
    h = TextRectHeight(w, status, flags);
    DrawTextRect(x, y, w, h, status, flags);
    y += h + px(s, 40);
    SetFont(s->body_font, DGRAY);
    DrawTextRect(x, y, w, s->primary_button.y - px(s, 30) - y, pbr_tr(PBR_S_JOB_BACKGROUND), flags);
    /* Not while Wi-Fi connects (the app cannot take a tap then) nor once cancelled. */
    if (recap_job_cancellable(s)) {
        s->cancel_button = s->primary_button;
        draw_button(s, &s->cancel_button, s->button_font, pbr_tr(PBR_S_BTN_CANCEL), 0);
    }
}

static void draw_book(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    s->cancel_button = make_rect(0, 0, 0, 0); /* placed again below when shown */
    if (!b) return;
    draw_strip(s, b);
    if (s->state == RECAP_READY) draw_recap_ready(s, b);
    else if (recap_job_for(s, b->book_id)) draw_job_progress(s);
    else draw_recap_prompt(s);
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
        case VIEW_LIST: draw_list(s); break;
        case VIEW_BOOK: draw_book(s); break;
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
    int footer_y, w, below_strip, header_h, m, footer_h, pager_w, button_h;

    memset(s, 0, sizeof *s);
    s->selected = -1;
    s->needs_full = 1; /* the launcher is on screen */
    /* Follow the reader's dark mode like the firmware's own apps: the firmware
     * then inverts the whole screen (backgrounds, text, theme icons). Only the
     * covers need care, see draw_cover(). */
    IvSetAppCapability(IvGetAppCapability() | APP_CAPABILITY_SUPPORT_SCREEN_INVERSION);
    SetPanelType(PANEL_ENABLED);
    s->screen_w = w = ScreenWidth();
    /* Shorter side of the whole screen, so the scale does not depend on the
     * status bar or on the orientation. */
    s->scale = ScreenWidth() < ScreenHeight() ? ScreenWidth() : ScreenHeight();
    /* With the status bar enabled the firmware already shifts the drawing area
     * below it: y = 0 is the first row under the bar, and the visible height is
     * ScreenHeight() minus the bar (BetterStats does the same). Adding the bar
     * height again leaves a blank band on top and cuts the footer off. */
    s->screen_h = ScreenHeight() - PanelHeight();
    s->top = 0;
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

    m = px(s, MARGIN);
    header_h = px(s, 98); /* roomy: the theme icons are never squeezed */
    s->header = make_rect(0, s->top, w, header_h);
    layout_header(s); /* button rects follow the view; redone on every draw */
    /* Breathing room between the header rule and the screen content. */
    s->content_top = s->top + header_h + px(s, 17);

    footer_h = px(s, FOOTER_H);
    pager_w = px(s, 160);
    footer_y = s->screen_h - footer_h - px(s, 16);
    s->footer_prev = make_rect(m, footer_y, pager_w, footer_h);
    s->footer_next = make_rect(w - m - pager_w, footer_y, pager_w, footer_h);
    s->footer_mid = make_rect(m + pager_w, footer_y, w - 2 * m - 2 * pager_w, footer_h);
    /* The list has no footer: it runs to the bottom edge, with as many full
     * rows as fit and PEEK_TENTHS of the next one cut by the screen. Rows grow
     * (never shrink below ROW_H) so that exactly that much peeks out. */
    s->list_top = s->content_top;
    {
        const int avail = s->screen_h - s->list_top;
        s->rows_per_page = (avail * 10 / px(s, ROW_H) - PEEK_TENTHS) / 10;
        if (s->rows_per_page < 1) s->rows_per_page = 1;
        s->row_h = avail * 10 / (s->rows_per_page * 10 + PEEK_TENTHS);
        if (s->row_h < px(s, ROW_H)) s->row_h = px(s, ROW_H);
    }
    /* Square buttons flush with the bottom corners: "^" left, "v" right. */
    s->list_up = make_rect(0, s->screen_h - px(s, SCROLL_D), px(s, SCROLL_D), px(s, SCROLL_D));
    s->list_down = make_rect(w - px(s, SCROLL_D), s->list_up.y, px(s, SCROLL_D), px(s, SCROLL_D));

    s->strip = make_rect(m, s->content_top, w - 2 * m, px(s, STRIP_H));
    below_strip = s->strip.y + s->strip.h;
    s->recap_title_row = make_rect(m, below_strip + px(s, 20), w - 2 * m, px(s, 56));
    s->content = make_rect(m, s->recap_title_row.y + s->recap_title_row.h + px(s, 20), w - 2 * m, 0);
    s->content.h = footer_y - px(s, 16) - s->content.y;
    button_h = px(s, BUTTON_H);
    s->primary_button = make_rect(m + px(s, 60), below_strip + px(s, 380), w - 2 * m - px(s, 120), button_h);
    if (s->primary_button.y + button_h > footer_y) s->primary_button.y = footer_y - button_h;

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
    if (!s->list_loaded) load_list(s);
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

/* The firmware keeps the app running when the reader opens another one, and
 * brings it back as it was. Meanwhile books may have been read further, so
 * entering the app again starts over from a freshly loaded list. Except while
 * the recap of the book on screen is being created (back from the firmware's
 * Wi-Fi window, for instance): its page stays, and the list is loaded again
 * when going back to it. */
void recap_screen_foreground(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    if (!s->in_background || s->busy) return; /* not back from elsewhere (first start) */
    s->in_background = 0;
    if (s->view == VIEW_BOOK && b && recap_job_for(s, b->book_id)) {
        s->list_stale = 1; /* not now: the open book points into the list */
        recap_redraw(s, 0);
        return;
    }
    free_cover(s);
    s->view = VIEW_LIST;
    s->list_loaded = 0;
    recap_screen_show(s);
}

/* ---------- navigation and input ---------- */

static void go_to_list(recap_screen *s)
{
    free_cover(s);
    s->view = VIEW_LIST;
    if (s->list_stale) s->list_loaded = 0;
    s->list_stale = 0;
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

/* Current page of the recap pager (and how many there are), or NULL when the
 * view has none. */
static int *pager_page(recap_screen *s, int *pages)
{
    if (s->view == VIEW_BOOK && s->state == RECAP_READY) {
        *pages = s->page_count;
        return &s->page;
    }
    return NULL;
}

/* Next/previous: scrolls the list, or turns the recap page. */
static int page_move(recap_screen *s, int forward)
{
    int pages, *page;
    if (s->view == VIEW_LIST) return list_scroll(s, forward);
    page = pager_page(s, &pages);
    if (!page) return 0;
    if (forward && *page + 1 < pages) (*page)++;
    else if (!forward && *page > 0) (*page)--;
    else return 1;
    recap_redraw(s, 0);
    return 1;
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
    int pages = 0, *page = pager_page(s, &pages);
    size_t i;

    layout_header(s);
    for (i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        if (!icons[i] || buttons[i]->w <= 0 || !in_rect(buttons[i], x, y)) continue;
        /* Arrows are drawn only when there is somewhere to go that way. */
        if (buttons[i] == &s->footer_prev && !(page && *page > 0)) continue;
        if (buttons[i] == &s->footer_next && !(page && *page + 1 < pages)) continue;
        if (buttons[i] == &s->list_up && !(list && list_can_scroll(s, 0))) continue;
        if (buttons[i] == &s->list_down && !(list && list_can_scroll(s, 1))) continue;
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

/* ---------- taps ---------- */

static int tap(recap_screen *s, int x, int y)
{
    int row;

    /* Header. Home is only on the list (the app's start screen) and closes the
     * app; the book screen goes back to the list with back. */
    if (in_rect(&s->home_button, x, y)) {
        close_app(s);
        return 1;
    }
    if (in_rect(&s->back_button, x, y)) {
        go_back(s);
        return 1;
    }

    switch (s->view) {
        case VIEW_LIST:
            if (in_rect(&s->refresh_button, x, y)) {
                load_list(s);
                recap_redraw(s, 0);
                return 1;
            }
            /* A hidden button leaves the row below it tappable. */
            if (list_can_scroll(s, 0) && in_rect(&s->list_up, x, y)) return list_scroll(s, 0);
            if (list_can_scroll(s, 1) && in_rect(&s->list_down, x, y)) return list_scroll(s, 1);
            row = list_row_at(s, y);
            if (row < 0) return 0;
            recap_busy(s, pbr_tr(PBR_S_BUSY_OPENING));
            open_book(s, row);
            recap_finish(s);
            return 1;
        case VIEW_BOOK:
            /* Only drawn while this book's recap job can be cancelled. */
            if (s->cancel_button.w > 0 && in_rect(&s->cancel_button, x, y)) {
                recap_cancel(s);
                return 1;
            }
            if (s->state != RECAP_READY) {
                if (!in_rect(&s->primary_button, x, y)) return 0;
                recap_create(s);
                return 1;
            }
            if (!s->saved_info.current && in_rect(&s->update_button, x, y)) {
                recap_create(s);
                return 1;
            }
            if (in_rect(&s->footer_prev, x, y)) return page_move(s, 0);
            if (in_rect(&s->footer_next, x, y)) return page_move(s, 1);
            if (in_rect(&s->content, x, y)) return page_move(s, x >= s->screen_w / 2);
            return 0;
    }
    return 0;
}

int recap_screen_pointer_up(recap_screen *s, int x, int y)
{
    int handled;
    if (s->busy) return 1;
    layout_header(s); /* hit-test the buttons the current view shows */
    if (in_rect(&s->menu_button, x, y)) {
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
    free_thumbs(s);
    free_cover(s);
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
