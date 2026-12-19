/* StoryBack UI, LIST view: the books in progress (cover, title, author, % read,
 * saved recap), scrolled a screen at a time. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/pbr_recap_store.h"
#include "ui/inkview/recap_internal.h"

/* Sizes in design pixels, always passed through px(). */
#define ROW_H 230        /* one book (minimum; rows grow to fill the page) */
#define ROW_PAD 8        /* above and below the row's text */
#define ROW_AUTHOR_H 30  /* author line, right below the title */
#define ROW_GAP 24       /* space between the author and the progress bar */
#define ROW_BAR_H 32     /* progress bar and its % */
#define ROW_SAVED_GAP 12 /* space between the progress bar and "Recap saved" */
#define ROW_SAVED_H 32   /* "Recap saved" */
#define CHEVRON_W 56     /* ">" at the end of each row */
#define PEEK_TENTHS 4    /* tenths of the next row shown at the bottom, so more books clearly follow */
#define SCROLL_D 104     /* side of the square "^" / "v" buttons in the bottom corners */
#define THUMB_W 136
#define THUMB_H 196

/* Saved recaps looked at on each list load, to drop those of books that were
 * finished or removed from the reader. */
#define RECAP_PRUNE_MAX 256

/* The list has no footer: it runs to the bottom edge, with as many full rows
 * as fit and PEEK_TENTHS of the next one cut by the screen. Rows grow (never
 * shrink below ROW_H) so that exactly that much peeks out. */
void recap_list_layout(recap_screen *s)
{
    const int avail = s->screen_h - s->content_top, d = px(s, SCROLL_D);

    s->list_top = s->content_top;
    s->rows_per_page = (avail * 10 / px(s, ROW_H) - PEEK_TENTHS) / 10;
    if (s->rows_per_page < 1) s->rows_per_page = 1;
    s->row_h = avail * 10 / (s->rows_per_page * 10 + PEEK_TENTHS);
    if (s->row_h < px(s, ROW_H)) s->row_h = px(s, ROW_H);
    /* Square buttons flush with the bottom corners: "^" left, "v" right. */
    s->list_up = recap_rect_make(0, s->screen_h - d, d, d);
    s->list_down = recap_rect_make(s->screen_w - d, s->list_up.y, d, d);
}

/* The list scrolls vertically, rows_per_page full rows at a time (the book
 * peeking at the bottom becomes the first one); at the end it stops with the
 * last book on the last full row. */
static int max_first(const recap_screen *s)
{
    return s->book_count > s->rows_per_page ? s->book_count - s->rows_per_page : 0;
}

int recap_list_can_scroll(const recap_screen *s, int down)
{
    return down ? s->list_first < max_first(s) : s->list_first > 0;
}

/* One past the last book on screen: the full rows and the one peeking below. */
static int shown_end(const recap_screen *s)
{
    const int end = s->list_first + s->rows_per_page + 1;
    return end < s->book_count ? end : s->book_count;
}

static void load_visible_thumbs(recap_screen *s)
{
    int i;
    for (i = s->list_first; i < shown_end(s); i++) {
        if (s->thumb_tried[i]) continue;
        s->thumb_tried[i] = 1;
        s->thumbs[i] = recap_load_cover(s->books[i].path, px(s, THUMB_W), px(s, THUMB_H));
    }
}

void recap_list_free_thumbs(recap_screen *s)
{
    int i;
    for (i = 0; i < RECAP_MAX_BOOKS; i++) {
        free(s->thumbs[i]);
        s->thumbs[i] = NULL;
        s->thumb_tried[i] = 0;
    }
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

void recap_list_load(recap_screen *s)
{
    long ids[RECAP_PRUNE_MAX];
    PbrBookState states[RECAP_PRUNE_MAX];
    size_t count = 0, nids;
    PbrPosStatus ps;

    recap_busy(s, pbr_tr(PBR_S_BUSY_LOOKING));
    recap_list_free_thumbs(s);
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
void recap_list_draw(recap_screen *s)
{
    const int m = px(s, RECAP_MARGIN), chev_w = px(s, CHEVRON_W), thumb_w = px(s, THUMB_W);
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
    for (i = s->list_first; i < shown_end(s); i++, y += s->row_h) {
        const PbrBookPosition *b = &s->books[i];
        const int pct = pbr_position_percent(b);
        recap_rect chev = recap_rect_make(s->screen_w - m - chev_w, y, chev_w, s->row_h - 2);
        const int creating = recap_job_for(s, b->book_id);
        int ty = y + pad + spare, cover_bottom;

        recap_draw_icon(s->icon_row, &chev); /* ">" : tap the row to open the book */
        cover_bottom = recap_draw_cover(s, s->thumbs[i], m, y + (s->row_h - px(s, THUMB_H)) / 2, thumb_w,
                                        px(s, THUMB_H), s->small_font, recap_book_title(b));
        SetFont(s->title_font, BLACK);
        ty += recap_draw_title(tx, ty, tw, title_max, recap_book_title(b));
        SetFont(s->small_font, DGRAY);
        DrawTextRect(tx, ty, tw, author_h, recap_book_author(b), flags);
        ty += author_h + gap;
        if (pct >= 0) {
            recap_draw_progress(tx, ty + (bar_h - px(s, 20)) / 2, bar_w, px(s, 20), pct);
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
    if (recap_list_can_scroll(s, 0)) draw_float_button(s, &s->list_up, s->icon_up);
    if (recap_list_can_scroll(s, 1)) draw_float_button(s, &s->list_down, s->icon_down);
}

/* The book under y, the one peeking at the bottom included; -1 if none. */
static int row_at(const recap_screen *s, int y)
{
    int row;
    if (y < s->list_top || y >= s->screen_h) return -1;
    row = s->list_first + (y - s->list_top) / s->row_h;
    return row < shown_end(s) ? row : -1;
}

int recap_list_scroll(recap_screen *s, int down)
{
    int first = s->list_first + (down ? s->rows_per_page : -s->rows_per_page);
    if (first > max_first(s)) first = max_first(s);
    if (first < 0) first = 0;
    if (first != s->list_first) {
        s->list_first = first;
        load_visible_thumbs(s);
        recap_redraw(s, 0);
    }
    return 1;
}

int recap_list_tap(recap_screen *s, int x, int y)
{
    int row;
    if (recap_in_rect(&s->refresh_button, x, y)) {
        recap_list_load(s);
        recap_redraw(s, 0);
        return 1;
    }
    /* A hidden button leaves the row below it tappable. */
    if (recap_list_can_scroll(s, 0) && recap_in_rect(&s->list_up, x, y)) return recap_list_scroll(s, 0);
    if (recap_list_can_scroll(s, 1) && recap_in_rect(&s->list_down, x, y)) return recap_list_scroll(s, 1);
    row = row_at(s, y);
    if (row < 0) return 0;
    recap_busy(s, pbr_tr(PBR_S_BUSY_OPENING));
    recap_book_open(s, row);
    recap_finish(s);
    return 1;
}
