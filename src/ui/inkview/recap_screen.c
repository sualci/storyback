/* StoryBack UI: views, drawing, navigation and input dispatch. Recap layout is
 * in recap_layout.c, actions (verification, AI call, logs) in recap_actions.c
 * and the header menu in recap_menu.c. */
#include "ui/inkview/recap_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai/pbr_http_curl.h"
#include "app/pbr_recap_store.h"
#include "common/pbr_version.h"
#include "ui/inkview/recap_internal.h"
#include "ui/inkview/storyback_ui_icons.h"

#define MARGIN 28
#define TITLE_ROW_H 72   /* screen title row: [back] Title [refresh] */
#define ICON_BTN 96      /* touch width of an icon button */
#define FOOTER_H 72
#define ROW_H 230        /* one book in the list (minimum; rows grow to fill the page) */
#define CHEVRON_W 56     /* ">" at the end of each list row */
#define THUMB_W 136
#define THUMB_H 196
#define STRIP_H 270      /* book data strip */
#define STRIP_PAD 16
#define COVER_W 160
#define BUTTON_H 110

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

static const char *book_title(const PbrBookPosition *b)
{
    const char *slash;
    if (b->title[0]) return b->title;
    slash = strrchr(b->path, '/');
    return slash ? slash + 1 : b->path;
}

static const char *book_author(const PbrBookPosition *b)
{
    return b->author[0] ? b->author : "Unknown author";
}

static ibitmap *make_icon(const unsigned char *pixels)
{
    const int n = STORYBACK_UI_ICON_SIZE;
    ibitmap *b = (ibitmap *)malloc(sizeof(ibitmap) + (size_t)(n * n));
    if (!b) return NULL;
    b->width = b->height = (unsigned short)n;
    b->depth = 8;
    b->scanline = (unsigned short)n;
    memcpy(b->data, pixels, (size_t)(n * n));
    return b;
}

/* ---------- drawing primitives ---------- */

/* Density-independent size, as in BetterStats: n units of a 632 px wide screen. */
static int dp(const recap_screen *s, int n)
{
    return (n * s->screen_w + 316) / 632;
}

/* BetterStats' home icon: a solid house (triangle roof, square body) with a
 * white door, centered on (cx, cy). */
static void draw_home_icon(const recap_screen *s, int cx, int cy)
{
    const int w = dp(s, 24), roof = dp(s, 10), top = cy - w / 2;
    int i;
    for (i = 0; i < roof; i++) {
        int half = (i + 1) * w / (2 * roof);
        FillArea(cx - half, top + i, 2 * half, 1, BLACK);
    }
    FillArea(cx - w / 2 + dp(s, 3), top + roof, w - dp(s, 6), w - roof, BLACK);
    FillArea(cx - dp(s, 3), cy + dp(s, 4), dp(s, 6), dp(s, 8), WHITE);
}

/* BetterStats' menu icon: three thin horizontal bars centered on (cx, cy). */
static void draw_menu_icon(const recap_screen *s, int cx, int cy)
{
    const int w = dp(s, 18), th = dp(s, 2), gap = dp(s, 5);
    int k;
    for (k = -1; k <= 1; k++) FillArea(cx - w / 2, cy + k * (th + gap) - th / 2, w, th, BLACK);
}

static void draw_icon(const ibitmap *icon, const recap_rect *r)
{
    if (icon) DrawBitmap(r->x + (r->w - icon->width) / 2, r->y + (r->h - icon->height) / 2, icon);
}

static void draw_button(const recap_rect *r, ifont *font, const char *label, int filled)
{
    FillArea(r->x, r->y, r->w, r->h, filled ? BLACK : WHITE);
    DrawRect(r->x, r->y, r->w, r->h, BLACK);
    if (!filled) DrawRect(r->x + 1, r->y + 1, r->w - 2, r->h - 2, BLACK);
    SetFont(font, filled ? WHITE : BLACK);
    DrawTextRect(r->x + 8, r->y, r->w - 16, r->h, label, ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
}

static void draw_progress(int x, int y, int w, int h, int percent)
{
    DrawRect(x, y, w, h, BLACK);
    if (percent > 0) FillArea(x + 2, y + 2, (w - 4) * percent / 100, h - 4, DGRAY);
}

static void draw_cover(const ibitmap *bm, int x, int y, int w, int h, ifont *font, const char *title)
{
    if (bm) {
        int bx = x + (w - (int)bm->width) / 2, by = y + (h - (int)bm->height) / 2;
        DrawBitmap(bx < x ? x : bx, by < y ? y : by, bm);
        return;
    }
    /* Placeholder: grey card with the title. */
    FillArea(x, y, w, h, LGRAY);
    DrawRect(x, y, w, h, DGRAY);
    SetFont(font, BLACK);
    DrawTextRect(x + 8, y + 8, w - 16, h - 16, title, ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
}

/* App header: [home] StoryBack [menu], with a rule below. */
static void draw_header(recap_screen *s)
{
    const recap_rect *h = &s->header;
    draw_home_icon(s, dp(s, 28), h->y + h->h / 2);
    draw_menu_icon(s, s->screen_w - dp(s, 28), h->y + h->h / 2);
    SetFont(s->header_font, BLACK);
    DrawTextRect(h->x + ICON_BTN, h->y, h->w - 2 * ICON_BTN, h->h, STORYBACK_NAME,
                 ALIGN_CENTER | VALIGN_MIDDLE);
    FillArea(0, h->y + h->h - 2, s->screen_w, 2, BLACK);
}

/* Screen title row: optional [back] arrow, the title, optional [refresh]. */
static void draw_title_row(recap_screen *s, const char *title, int with_back, int with_refresh)
{
    const recap_rect *r = &s->title_row;
    int x = r->x, w = r->w;
    if (with_back) {
        draw_icon(s->icon_back, &s->back_button);
        x = s->back_button.x + s->back_button.w + 4;
        w = r->x + r->w - x;
    }
    if (with_refresh) {
        draw_icon(s->icon_refresh, &s->refresh_button);
        w = s->refresh_button.x - x - 8;
    }
    SetFont(s->title_font, BLACK);
    DrawTextRect(x, r->y, w, r->h, title, ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
}

/* Footer: [<]  label  [>]; arrows only when there is somewhere to go. With
 * `always` the label is also shown when everything fits in one page. */
static void draw_pager(recap_screen *s, int page, int pages, const char *line, int always)
{
    if (pages <= 1 && !always) return;
    if (page > 0) draw_icon(s->icon_prev, &s->footer_prev);
    if (page + 1 < pages) draw_icon(s->icon_next, &s->footer_next);
    SetFont(s->body_font, BLACK);
    DrawTextRect(s->footer_mid.x, s->footer_mid.y, s->footer_mid.w, s->footer_mid.h, line,
                 ALIGN_CENTER | VALIGN_MIDDLE);
}

static void clear_screen(recap_screen *s)
{
    ClearScreen();
    FillArea(0, 0, s->screen_w, s->screen_h, WHITE);
}

void recap_busy(recap_screen *s, const char *msg)
{
    s->busy = msg;
    clear_screen(s);
    draw_header(s);
    SetFont(s->title_font, BLACK);
    DrawTextRect(MARGIN, s->screen_h / 3, s->screen_w - 2 * MARGIN, 240, msg, ALIGN_CENTER | VALIGN_MIDDLE);
    DrawPanel(NULL, "", NULL, -1);
    SoftUpdate();
}

/* ---------- LIST ---------- */

static int list_pages(const recap_screen *s)
{
    return s->book_count == 0 ? 1 : (s->book_count + s->rows_per_page - 1) / s->rows_per_page;
}

static void load_thumbs_for_page(recap_screen *s)
{
    int i, first = s->list_page * s->rows_per_page;
    for (i = first; i < s->book_count && i < first + s->rows_per_page; i++) {
        if (s->thumb_tried[i]) continue;
        s->thumb_tried[i] = 1;
        /* Firmware cover extraction (same engine as the library view). */
        s->thumbs[i] = GetBookCover(s->books[i].path, THUMB_W, THUMB_H);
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
    if (s->view == VIEW_BOOK && s->state == RECAP_READY && s->selected >= 0 && !s->saved[s->selected])
        s->state = RECAP_NONE;
}

static void load_list(recap_screen *s)
{
    size_t count = 0;
    PbrPosStatus ps;

    recap_busy(s, "Looking for your books...");
    free_thumbs(s);
    memset(s->books, 0, sizeof s->books);
    ps = pbr_position_recent(RECAP_FIRMWARE_DB, RECAP_TMP_DIR, s->books, RECAP_MAX_BOOKS, &count);
    s->book_count = (int)count;
    s->list_page = 0;
    s->list_loaded = 1;
    s->list_error[0] = 0;
    if (ps != PBR_POS_OK)
        snprintf(s->list_error, sizeof s->list_error,
                 "The reader's library could not be read (%s). Tap the refresh button to try again.",
                 pbr_position_status_string(ps));
    recap_refresh_saved_flags(s);
    if (s->book_count) {
        recap_busy(s, "Loading covers...");
        load_thumbs_for_page(s);
    }
    s->busy = NULL;
}

static void draw_list(recap_screen *s)
{
    int i, y = s->list_top, first, pages = list_pages(s), pad = (s->row_h - ROW_H) / 2;
    char line[96];

    draw_title_row(s, "In progress", 0, 1);
    FillArea(MARGIN, y - 8, s->screen_w - 2 * MARGIN, 1, DGRAY);
    if (s->book_count == 0) {
        SetFont(s->body_font, BLACK);
        DrawTextRect(MARGIN + 20, y + 80, s->screen_w - 2 * MARGIN - 40, 500,
                     s->list_error[0] ? s->list_error
                                      : "No books in progress.\n\nOpen an EPUB book and read a few pages. "
                                        "Then come back here and tap the refresh button.",
                     ALIGN_CENTER | VALIGN_TOP);
    }
    first = s->list_page * s->rows_per_page;
    for (i = first; i < s->book_count && i < first + s->rows_per_page; i++, y += s->row_h) {
        const PbrBookPosition *b = &s->books[i];
        int tx = MARGIN + THUMB_W + 28, tw = s->screen_w - tx - MARGIN - CHEVRON_W;
        int pct = pbr_position_percent(b), bar_w = tw - 130 > 420 ? 420 : tw - 130;
        int top = y;
        recap_rect chev = make_rect(s->screen_w - MARGIN - CHEVRON_W, y, CHEVRON_W, s->row_h - 2);

        draw_icon(s->icon_next, &chev); /* ">" : tap the row to open the book */
        y += pad; /* spare height of the page is split above and below the row content */

        draw_cover(s->thumbs[i], MARGIN, y + 14, THUMB_W, THUMB_H, s->small_font, book_title(b));
        SetFont(s->heading_font, BLACK);
        DrawTextRect(tx, y + 14, tw, 84, book_title(b), ALIGN_LEFT | VALIGN_TOP | DOTS);
        SetFont(s->small_font, DGRAY);
        DrawTextRect(tx, y + 102, tw, 36, book_author(b), ALIGN_LEFT | VALIGN_TOP | DOTS);
        if (pct >= 0) {
            draw_progress(tx, y + 152, bar_w, 20, pct);
            snprintf(line, sizeof line, "%d %%", pct);
            SetFont(s->body_font, BLACK);
            DrawTextRect(tx + bar_w + 16, y + 142, 120, 40, line, ALIGN_LEFT | VALIGN_MIDDLE);
        }
        if (s->saved[i]) {
            SetFont(s->small_font, BLACK);
            DrawTextRect(tx, y + 184, tw, 34, "Recap saved", ALIGN_LEFT | VALIGN_TOP);
        }
        y = top;
        FillArea(MARGIN, y + s->row_h - 2, s->screen_w - 2 * MARGIN, 1, LGRAY);
    }
    /* Footer on every list: how many books there are and which page this is, so
     * it is clear when more books follow. */
    FillArea(MARGIN, s->footer_prev.y - 6, s->screen_w - 2 * MARGIN, 1, DGRAY);
    if (s->book_count > 0) {
        if (pages > 1)
            snprintf(line, sizeof line, "Page %d of %d  -  %d books", s->list_page + 1, pages, s->book_count);
        else
            snprintf(line, sizeof line, s->book_count == 1 ? "1 book" : "%d books", s->book_count);
        draw_pager(s, s->list_page, pages, line, 1);
    }
}

static int list_row_at(const recap_screen *s, int y)
{
    int row;
    if (y < s->list_top || y >= s->footer_prev.y - 16) return -1;
    row = (y - s->list_top) / s->row_h;
    if (row >= s->rows_per_page) return -1;
    row += s->list_page * s->rows_per_page;
    return row < s->book_count ? row : -1;
}

/* ---------- BOOK ---------- */

static void open_book(recap_screen *s, int index)
{
    s->selected = index;
    free_cover(s);
    s->cover = GetBookCover(s->books[index].path, COVER_W, STRIP_H - 2 * STRIP_PAD);
    s->state = RECAP_NONE;
    s->page = s->page_count = 0;
    s->view = VIEW_BOOK;
    recap_load_saved(s);
}

static void draw_strip(recap_screen *s, const PbrBookPosition *b)
{
    const recap_rect *r = &s->strip;
    int cx = r->x + STRIP_PAD, cy = r->y + STRIP_PAD, ch = r->h - 2 * STRIP_PAD;
    int tx = cx + COVER_W + 24, tw = r->x + r->w - STRIP_PAD - tx, y = cy, pct = pbr_position_percent(b);
    char line[160], date[32];

    DrawRect(r->x, r->y, r->w, r->h, DGRAY);
    draw_cover(s->cover, cx, cy, COVER_W, ch, s->small_font, book_title(b));
    SetFont(s->heading_font, BLACK);
    DrawTextRect(tx, y, tw, 84, book_title(b), ALIGN_LEFT | VALIGN_TOP | DOTS);
    y += 88;
    SetFont(s->small_font, DGRAY);
    DrawTextRect(tx, y, tw, 34, book_author(b), ALIGN_LEFT | VALIGN_TOP | DOTS);
    y += 46;
    if (pct >= 0) {
        int bar_w = tw - 120 > 360 ? 360 : tw - 120;
        draw_progress(tx, y + 6, bar_w, 18, pct);
        snprintf(line, sizeof line, "%d %%", pct);
        SetFont(s->body_font, BLACK);
        DrawTextRect(tx + bar_w + 14, y, 110, 32, line, ALIGN_LEFT | VALIGN_MIDDLE);
        y += 40;
        snprintf(line, sizeof line, "Page %ld of %ld", b->cpage + 1, b->npage);
        SetFont(s->small_font, BLACK);
        DrawTextRect(tx, y, tw, 32, line, ALIGN_LEFT | VALIGN_TOP);
        y += 34;
    }
    date_string(b->opentime, date, sizeof date);
    if (date[0]) {
        snprintf(line, sizeof line, "Last read: %s", date);
        SetFont(s->small_font, DGRAY);
        DrawTextRect(tx, y, s->details_button.x - tx - 8, 32, line, ALIGN_LEFT | VALIGN_TOP | DOTS);
    }
    draw_button(&s->details_button, s->small_font, "Details", 0);
}

static void draw_recap_ready(recap_screen *s, const PbrBookPosition *b)
{
    const recap_rect *t = &s->recap_title_row;
    char line[96], date[32];
    recap_page nxt;

    if (b->npage > 0) snprintf(line, sizeof line, "Recap up to page %ld", b->cpage + 1);
    else snprintf(line, sizeof line, "Recap up to your position");
    SetFont(s->heading_font, BLACK);
    DrawTextRect(t->x, t->y, t->w - 240, t->h, line, ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
    date_string(s->saved_created, date, sizeof date);
    if (date[0]) {
        SetFont(s->small_font, DGRAY);
        DrawTextRect(t->x + t->w - 240, t->y, 240, t->h, date, ALIGN_RIGHT | VALIGN_MIDDLE);
    }
    FillArea(t->x, t->y + t->h + 4, t->w, 1, DGRAY);
    recap_layout_page(s, s->pages[s->page], &nxt);
    snprintf(line, sizeof line, "Page %d of %d", s->page + 1, s->page_count);
    draw_pager(s, s->page, s->page_count, line, 0);
}

/* No recap yet, or the last attempt failed: a short explanation and the
 * button that starts (or retries) the recap. */
static void draw_recap_prompt(recap_screen *s)
{
    int x = MARGIN + 40, w = s->screen_w - 2 * x, y = s->strip.y + s->strip.h + 56;
    const int flags = ALIGN_CENTER | VALIGN_TOP;
    int h;

    if (s->state == RECAP_ERROR) {
        SetFont(s->heading_font, BLACK);
        h = TextRectHeight(w, s->error_title, flags);
        DrawTextRect(x, y, w, h, s->error_title, flags);
        y += h + 24;
        SetFont(s->body_font, BLACK);
        h = TextRectHeight(w, s->error_hint, flags);
        DrawTextRect(x, y, w, h, s->error_hint, flags);
        y += h + 20;
        if (s->error_detail[0]) {
            SetFont(s->small_font, DGRAY);
            DrawTextRect(x, y, w, s->primary_button.y - 20 - y, s->error_detail, flags | DOTS);
        }
        draw_button(&s->primary_button, s->button_font, "Try again", 1);
        return;
    }
    SetFont(s->heading_font, BLACK);
    DrawTextRect(x, y, w, 50, "No recap for this point yet", flags);
    y += 76;
    SetFont(s->body_font, DGRAY);
    DrawTextRect(x, y, w, s->primary_button.y - 30 - y,
                 "StoryBack summarizes what you have read so far: the plot, the characters and "
                 "where you left off, without spoilers.\n\nThe text you have read is sent to the AI "
                 "service you set up in Menu > AI settings.",
                 flags);
    draw_button(&s->primary_button, s->button_font, "Create recap", 1);
}

static void draw_book(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    if (!b) return;
    draw_title_row(s, "Book", 1, 0);
    draw_strip(s, b);
    if (s->state == RECAP_READY) draw_recap_ready(s, b);
    else draw_recap_prompt(s);
}

/* ---------- DETAILS ---------- */

static void draw_details(recap_screen *s)
{
    draw_title_row(s, "Technical details", 1, 0);
    SetFont(s->small_font, BLACK);
    DrawTextRect(MARGIN, s->list_top, s->screen_w - 2 * MARGIN, s->footer_prev.y - 20 - s->list_top, s->text,
                 ALIGN_LEFT | VALIGN_TOP);
}

/* ---------- main draw ---------- */

void recap_redraw(recap_screen *s, int full)
{
    clear_screen(s);
    draw_header(s);
    switch (s->view) {
        case VIEW_LIST: draw_list(s); break;
        case VIEW_BOOK: draw_book(s); break;
        case VIEW_DETAILS: draw_details(s); break;
    }
    DrawPanel(NULL, "", NULL, -1); /* firmware status bar: clock, battery, Wi-Fi */
    if (full)
        FullUpdate();
    else
        SoftUpdate();
}

void recap_finish(recap_screen *s)
{
    s->busy = NULL;
    recap_redraw(s, 1);
}

/* ---------- lifecycle ---------- */

void recap_screen_init(recap_screen *s)
{
    const char *family = iv_get_default_font(FONT_FAMILY);
    const char *bold = iv_get_default_font(FONT_BOLD);
    int footer_y, w, below_strip, header_h;

    memset(s, 0, sizeof *s);
    s->selected = -1;
    SetPanelType(PANEL_ENABLED);
    s->screen_w = w = ScreenWidth();
    /* With the status bar enabled the firmware already shifts the drawing area
     * below it: y = 0 is the first row under the bar, and the visible height is
     * ScreenHeight() minus the bar (BetterStats does the same). Adding the bar
     * height again leaves a blank band on top and cuts the footer off. */
    s->screen_h = ScreenHeight() - PanelHeight();
    s->top = 0;
    s->header_font = OpenFont(bold, 42, 1);
    s->title_font = OpenFont(bold, 38, 1);
    s->heading_font = OpenFont(bold, 32, 1);
    s->body_font = OpenFont(family, 30, 1);
    s->small_font = OpenFont(family, 26, 1);
    s->button_font = OpenFont(bold, 32, 1);
    s->icon_refresh = make_icon(storyback_ui_refresh);
    s->icon_back = make_icon(storyback_ui_back);
    s->icon_prev = make_icon(storyback_ui_prev);
    s->icon_next = make_icon(storyback_ui_next);

    header_h = dp(s, 58); /* BetterStats' header height: roomy, icons not squeezed */
    s->header = make_rect(0, s->top, w, header_h);
    s->home_button = make_rect(0, s->top, ICON_BTN, header_h);
    s->menu_button = make_rect(w - ICON_BTN, s->top, ICON_BTN, header_h);
    s->title_row = make_rect(MARGIN, s->top + header_h + 4, w - 2 * MARGIN, TITLE_ROW_H);
    s->back_button = make_rect(MARGIN - 20, s->title_row.y, ICON_BTN, TITLE_ROW_H);
    s->refresh_button = make_rect(w - MARGIN + 20 - ICON_BTN, s->title_row.y, ICON_BTN, TITLE_ROW_H);

    footer_y = s->screen_h - FOOTER_H - 16;
    s->footer_prev = make_rect(MARGIN, footer_y, 160, FOOTER_H);
    s->footer_next = make_rect(w - MARGIN - 160, footer_y, 160, FOOTER_H);
    s->footer_mid = make_rect(MARGIN + 160, footer_y, w - 2 * MARGIN - 320, FOOTER_H);

    s->list_top = s->title_row.y + TITLE_ROW_H + 12;
    s->rows_per_page = (footer_y - 12 - s->list_top) / ROW_H;
    if (s->rows_per_page < 1) s->rows_per_page = 1;
    /* Spread the leftover height over the rows: no blank band above the footer. */
    s->row_h = (footer_y - 12 - s->list_top) / s->rows_per_page;
    if (s->row_h < ROW_H) s->row_h = ROW_H;

    s->strip = make_rect(MARGIN, s->list_top, w - 2 * MARGIN, STRIP_H);
    s->details_button = make_rect(s->strip.x + s->strip.w - STRIP_PAD - 170,
                                  s->strip.y + s->strip.h - STRIP_PAD - 56, 170, 56);
    below_strip = s->strip.y + s->strip.h;
    s->recap_title_row = make_rect(MARGIN, below_strip + 20, w - 2 * MARGIN, 56);
    s->content = make_rect(MARGIN, s->recap_title_row.y + s->recap_title_row.h + 20, w - 2 * MARGIN, 0);
    s->content.h = footer_y - 16 - s->content.y;
    s->primary_button = make_rect(MARGIN + 60, below_strip + 380, w - 2 * MARGIN - 120, BUTTON_H);
    if (s->primary_button.y + BUTTON_H > footer_y) s->primary_button.y = footer_y - BUTTON_H;

    pbr_http_curl_global_init();
    recap_migrate_legacy_data();
    recap_register_launcher();
    /* A previous launch may already have verified the same position. */
    pbr_recap_session_load(&s->session, RECAP_CACHE_FILE);
}

void recap_screen_show(recap_screen *s)
{
    if (s->busy) return;
    if (!s->list_loaded) load_list(s);
    recap_redraw(s, 1);
}

/* ---------- navigation and input ---------- */

static void go_to_list(recap_screen *s)
{
    free_cover(s);
    s->view = VIEW_LIST;
    recap_redraw(s, 1);
}

static void go_back(recap_screen *s)
{
    switch (s->view) {
        case VIEW_LIST: CloseApp(); return;
        case VIEW_BOOK: go_to_list(s); return;
        case VIEW_DETAILS:
            s->view = VIEW_BOOK;
            recap_redraw(s, 1);
            return;
    }
}

static int page_move(recap_screen *s, int forward)
{
    int *page, pages;
    if (s->view == VIEW_BOOK && s->state == RECAP_READY) {
        page = &s->page;
        pages = s->page_count;
    } else if (s->view == VIEW_LIST) {
        page = &s->list_page;
        pages = list_pages(s);
    } else {
        return 0;
    }
    if (forward && *page + 1 < pages) (*page)++;
    else if (!forward && *page > 0) (*page)--;
    else return 1;
    if (s->view == VIEW_LIST) load_thumbs_for_page(s);
    recap_redraw(s, 0);
    return 1;
}

int recap_screen_pointer_up(recap_screen *s, int x, int y)
{
    int row;
    if (s->busy) return 1;

    /* Header, the same on every screen. Home leaves the book screens; on the
     * list (the app's start screen) it closes the app. */
    if (in_rect(&s->home_button, x, y)) {
        if (s->view == VIEW_LIST) CloseApp();
        else go_to_list(s);
        return 1;
    }
    if (in_rect(&s->menu_button, x, y)) {
        recap_open_menu(s);
        return 1;
    }
    if (s->view != VIEW_LIST && in_rect(&s->back_button, x, y)) {
        go_back(s);
        return 1;
    }

    switch (s->view) {
        case VIEW_LIST:
            if (in_rect(&s->refresh_button, x, y)) {
                load_list(s);
                recap_redraw(s, 1);
                return 1;
            }
            if (in_rect(&s->footer_prev, x, y)) return page_move(s, 0);
            if (in_rect(&s->footer_next, x, y)) return page_move(s, 1);
            row = list_row_at(s, y);
            if (row < 0) return 0;
            recap_busy(s, "Opening...");
            open_book(s, row);
            recap_finish(s);
            return 1;
        case VIEW_BOOK:
            if (in_rect(&s->details_button, x, y)) {
                recap_show_details(s);
                return 1;
            }
            if (s->state != RECAP_READY) {
                if (!in_rect(&s->primary_button, x, y)) return 0;
                recap_create(s);
                return 1;
            }
            if (in_rect(&s->footer_prev, x, y)) return page_move(s, 0);
            if (in_rect(&s->footer_next, x, y)) return page_move(s, 1);
            if (in_rect(&s->content, x, y)) return page_move(s, x >= s->screen_w / 2);
            return 0;
        case VIEW_DETAILS:
            return 0;
    }
    return 0;
}

int recap_screen_key_up(recap_screen *s, int key)
{
    if (s->busy) return 1;
    switch (key) {
        case IV_KEY_BACK: go_back(s); return 1;
        case IV_KEY_HOME: CloseApp(); return 1;
        case IV_KEY_MENU: recap_open_menu(s); return 1;
        case IV_KEY_NEXT:
        case IV_KEY_RIGHT:
        case IV_KEY_DOWN: return page_move(s, 1);
        case IV_KEY_PREV:
        case IV_KEY_LEFT:
        case IV_KEY_UP: return page_move(s, 0);
        case IV_KEY_OK:
            if (s->view == VIEW_BOOK && s->state != RECAP_READY) {
                recap_create(s);
                return 1;
            }
            return 0;
        default: return 0;
    }
}

void recap_screen_destroy(recap_screen *s)
{
    ibitmap **icons[] = {&s->icon_refresh, &s->icon_back, &s->icon_prev,
                         &s->icon_next};
    ifont **fonts[] = {&s->header_font, &s->title_font, &s->heading_font, &s->body_font, &s->small_font,
                       &s->button_font};
    size_t i;
    free_thumbs(s);
    free_cover(s);
    for (i = 0; i < sizeof icons / sizeof icons[0]; i++) {
        free(*icons[i]);
        *icons[i] = NULL;
    }
    for (i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
        if (*fonts[i]) CloseFont(*fonts[i]);
        *fonts[i] = NULL;
    }
    pbr_http_curl_global_cleanup();
}
