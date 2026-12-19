/* StoryBack UI, BOOK view: the book's data strip and below it the saved recap
 * (paginated), its creation in progress, the button to create it, or the last
 * error. The recap text itself is laid out by recap_layout.c. */
#include <stdio.h>
#include <stdlib.h>

#include "ui/inkview/recap_internal.h"

/* Sizes in design pixels, always passed through px(). */
#define FOOTER_H 72
#define PAGER_W 160      /* touch width of each pager arrow */
#define STRIP_H 270      /* book data strip */
#define STRIP_PAD 16
#define COVER_W 160
#define BUTTON_H 110

void recap_book_layout(recap_screen *s)
{
    const int w = s->screen_w, m = px(s, RECAP_MARGIN), footer_h = px(s, FOOTER_H), pager_w = px(s, PAGER_W);
    const int footer_y = s->screen_h - footer_h - px(s, 16), button_h = px(s, BUTTON_H);
    int below_strip;

    s->footer_prev = recap_rect_make(m, footer_y, pager_w, footer_h);
    s->footer_next = recap_rect_make(w - m - pager_w, footer_y, pager_w, footer_h);
    s->footer_mid = recap_rect_make(m + pager_w, footer_y, w - 2 * m - 2 * pager_w, footer_h);
    s->strip = recap_rect_make(m, s->content_top, w - 2 * m, px(s, STRIP_H));
    below_strip = s->strip.y + s->strip.h;
    s->recap_title_row = recap_rect_make(m, below_strip + px(s, 20), w - 2 * m, px(s, 56));
    s->content = recap_rect_make(m, s->recap_title_row.y + s->recap_title_row.h + px(s, 20), w - 2 * m, 0);
    s->content.h = footer_y - px(s, 16) - s->content.y;
    s->primary_button = recap_rect_make(m + px(s, 60), below_strip + px(s, 380), w - 2 * m - px(s, 120), button_h);
    if (s->primary_button.y + button_h > footer_y) s->primary_button.y = footer_y - button_h;
}

void recap_book_free_cover(recap_screen *s)
{
    free(s->cover);
    s->cover = NULL;
}

void recap_book_open(recap_screen *s, int index)
{
    s->selected = index;
    recap_book_free_cover(s);
    s->cover = recap_load_cover(s->books[index].path, px(s, COVER_W), s->strip.h - 2 * px(s, STRIP_PAD));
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
    recap_draw_cover(s, s->cover, cx, cy, cover_w, ch, s->small_font, recap_book_title(b));
    SetFont(s->heading_font, BLACK);
    /* Up to two lines; the author goes right below the last one, as in the list. */
    y += recap_draw_title(tx, y, tw, px(s, 84), recap_book_title(b));
    SetFont(s->small_font, DGRAY);
    DrawTextRect(tx, y, tw, px(s, 34), recap_book_author(b), ALIGN_LEFT | VALIGN_TOP | DOTS);
    y = rest_y;
    if (pct >= 0) {
        int bar_w = tw - px(s, 120) > px(s, 360) ? px(s, 360) : tw - px(s, 120);
        recap_draw_progress(tx, y + px(s, 6), bar_w, px(s, 18), pct);
        snprintf(line, sizeof line, "%d %%", pct);
        SetFont(s->body_font, BLACK);
        DrawTextRect(tx + bar_w + px(s, 14), y, px(s, 110), px(s, 32), line, ALIGN_LEFT | VALIGN_MIDDLE);
        y += px(s, 40);
        snprintf(line, sizeof line, pbr_tr(PBR_S_STRIP_PAGE), b->cpage + 1, b->npage);
        SetFont(s->small_font, BLACK);
        DrawTextRect(tx, y, tw, px(s, 32), line, ALIGN_LEFT | VALIGN_TOP);
        y += px(s, 34);
    }
    recap_date_string(b->opentime, date, sizeof date);
    if (date[0]) {
        snprintf(line, sizeof line, pbr_tr(PBR_S_LAST_READ), date);
        SetFont(s->small_font, DGRAY);
        DrawTextRect(tx, y, tw, px(s, 32), line, ALIGN_LEFT | VALIGN_TOP | DOTS);
    }
}

/* Footer of the recap: [<]  label  [>]; arrows only when there is somewhere
 * to go. Nothing when everything fits in one page. */
static void draw_pager(recap_screen *s, const char *line)
{
    if (s->page_count <= 1) return;
    if (recap_book_can_turn(s, 0)) recap_draw_icon(s->icon_prev, &s->footer_prev);
    if (recap_book_can_turn(s, 1)) recap_draw_icon(s->icon_next, &s->footer_next);
    SetFont(s->body_font, BLACK);
    DrawTextRect(s->footer_mid.x, s->footer_mid.y, s->footer_mid.w, s->footer_mid.h, line,
                 ALIGN_CENTER | VALIGN_MIDDLE);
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
    s->update_button = recap_rect_make(0, 0, 0, 0);
    if (info->current) {
        recap_date_string(info->created, date, sizeof date);
        if (date[0]) {
            SetFont(s->small_font, DGRAY);
            DrawTextRect(t->x + t->w - right_w, t->y, right_w, t->h, date, ALIGN_RIGHT | VALIGN_MIDDLE);
        }
    } else if (recap_job_for(s, b->book_id) && recap_job_cancellable(s)) {
        /* The new one is on its way: the earlier recap stays readable meanwhile,
         * and the update can be stopped. */
        SetFont(s->button_font, BLACK);
        right_w = title_row_side_w(s, pbr_tr(PBR_S_BTN_CANCEL_UPDATE), px(s, 48));
        s->cancel_button = recap_rect_make(t->x + t->w - right_w, t->y, right_w, t->h);
        recap_draw_button(s, &s->cancel_button, s->button_font, pbr_tr(PBR_S_BTN_CANCEL_UPDATE), 0);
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
        s->update_button = recap_rect_make(t->x + t->w - right_w, t->y, right_w, t->h);
        recap_draw_button(s, &s->update_button, s->button_font, pbr_tr(PBR_S_BTN_UPDATE_RECAP), 0);
    }
    SetFont(s->heading_font, BLACK);
    DrawTextRect(t->x, t->y, t->w - right_w - px(s, 16), t->h, line, ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
    FillArea(t->x, t->y + t->h + px(s, 4), t->w, 1, DGRAY);
    recap_layout_page(s, s->pages[s->page], &nxt);
    snprintf(line, sizeof line, pbr_tr(PBR_S_PAGE_OF), s->page + 1, s->page_count);
    draw_pager(s, line);
}

/* Where the text below the strip starts when there is no recap to show:
 * the explanation above "Create recap", or what the job is doing. */
static void prompt_origin(const recap_screen *s, int *x, int *y, int *w)
{
    *x = px(s, RECAP_MARGIN + 40);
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
        recap_draw_button(s, &s->primary_button, s->button_font, pbr_tr(PBR_S_BTN_TRY_AGAIN), 1);
        return;
    }
    SetFont(s->heading_font, BLACK);
    DrawTextRect(x, y, w, px(s, 50), pbr_tr(PBR_S_NO_RECAP_TITLE), flags);
    y += px(s, 76);
    SetFont(s->body_font, DGRAY);
    DrawTextRect(x, y, w, s->primary_button.y - px(s, 30) - y, pbr_tr(PBR_S_NO_RECAP_BODY), flags);
    recap_draw_button(s, &s->primary_button, s->button_font, pbr_tr(PBR_S_BTN_CREATE_RECAP), 1);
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
        recap_draw_button(s, &s->cancel_button, s->button_font, pbr_tr(PBR_S_BTN_CANCEL), 0);
    }
}

void recap_book_draw(recap_screen *s)
{
    const PbrBookPosition *b = recap_selected_book(s);
    s->cancel_button = recap_rect_make(0, 0, 0, 0); /* placed again below when shown */
    if (!b) return;
    draw_strip(s, b);
    if (s->state == RECAP_READY) draw_recap_ready(s, b);
    else if (recap_job_for(s, b->book_id)) draw_job_progress(s);
    else draw_recap_prompt(s);
}

int recap_book_can_turn(const recap_screen *s, int forward)
{
    if (s->view != VIEW_BOOK || s->state != RECAP_READY) return 0;
    return forward ? s->page + 1 < s->page_count : s->page > 0;
}

int recap_book_turn(recap_screen *s, int forward)
{
    if (s->view != VIEW_BOOK || s->state != RECAP_READY) return 0; /* no pager */
    if (!recap_book_can_turn(s, forward)) return 1;                /* first or last page */
    s->page += forward ? 1 : -1;
    recap_redraw(s, 0);
    return 1;
}

int recap_book_tap(recap_screen *s, int x, int y)
{
    /* Only drawn while this book's recap job can be cancelled. */
    if (s->cancel_button.w > 0 && recap_in_rect(&s->cancel_button, x, y)) {
        recap_cancel(s);
        return 1;
    }
    if (s->state != RECAP_READY) {
        if (!recap_in_rect(&s->primary_button, x, y)) return 0;
        recap_create(s);
        return 1;
    }
    if (!s->saved_info.current && recap_in_rect(&s->update_button, x, y)) {
        recap_create(s);
        return 1;
    }
    if (recap_in_rect(&s->footer_prev, x, y)) return recap_book_turn(s, 0);
    if (recap_in_rect(&s->footer_next, x, y)) return recap_book_turn(s, 1);
    if (recap_in_rect(&s->content, x, y)) return recap_book_turn(s, x >= s->screen_w / 2);
    return 0;
}
