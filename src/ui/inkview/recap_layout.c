/* Recap text layout: splits the stored recap (pbr_ai_format_recap layout)
 * into blocks and paginates them for the RECAP view. */
#include <stdio.h>
#include <string.h>

#include "ui/inkview/recap_internal.h"

/* Section headings written by pbr_ai_format_recap(). The Spanish ones come from
 * recaps saved by earlier versions, which stay valid until the position moves. */
static const char *heading_label(const char *line)
{
    if (strcmp(line, "SUMMARY") == 0 || strcmp(line, "RESUMEN") == 0) return pbr_tr(PBR_S_HEAD_SUMMARY);
    if (strcmp(line, "CHARACTERS") == 0 || strcmp(line, "PERSONAJES") == 0) return pbr_tr(PBR_S_HEAD_CHARACTERS);
    if (strcmp(line, "WHERE YOU LEFT OFF") == 0 || strcmp(line, "DONDE LO DEJASTE") == 0)
        return pbr_tr(PBR_S_HEAD_WHERE_LEFT);
    return NULL;
}

static void add_block(recap_screen *s, int *used, recap_block_type type, const char *prefix,
                      const char *text, size_t len)
{
    size_t pl = prefix ? strlen(prefix) : 0;
    recap_block *b;
    if (s->block_count >= RECAP_MAX_BLOCKS) return;
    if ((size_t)*used + pl + len + 1 > sizeof s->recap_layout) return;
    b = &s->blocks[s->block_count++];
    b->type = type;
    b->start = *used;
    if (pl) memcpy(s->recap_layout + *used, prefix, pl);
    memcpy(s->recap_layout + *used + pl, text, len);
    *used += (int)(pl + len);
    s->recap_layout[(*used)++] = 0;
    b->len = (int)(pl + len);
}

static void build_blocks(recap_screen *s)
{
    const char *p = s->recap;
    int used = 0;
    s->block_count = 0;
    while (*p) {
        size_t n = strcspn(p, "\n");
        char line[64];
        const char *label;
        if (n > 0) {
            snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
            if (n < sizeof line && (label = heading_label(line)) != NULL)
                add_block(s, &used, BLOCK_HEADING, NULL, label, strlen(label));
            else if (n > 2 && p[0] == '-' && p[1] == ' ')
                add_block(s, &used, BLOCK_BULLET, "• ", p + 2, n - 2);
            else if (p[0] == '(')
                add_block(s, &used, BLOCK_NOTE, NULL, p, n);
            else
                add_block(s, &used, BLOCK_PARA, NULL, p, n);
        }
        p += n;
        if (*p) p++;
    }
}

static ifont *block_font(const recap_screen *s, recap_block_type t)
{
    switch (t) {
        case BLOCK_HEADING: return s->heading_font;
        case BLOCK_NOTE: return s->small_font;
        default: return s->body_font;
    }
}

int recap_layout_page(recap_screen *s, recap_page start, recap_page *next)
{
    const recap_rect *c = &s->content;
    int y = c->y, bottom = c->y + c->h, b, line_h;
    const int flags = ALIGN_LEFT | VALIGN_TOP;

    SetFont(s->body_font, BLACK);
    line_h = TextRectHeight(c->w, "Ag", flags);
    for (b = start.block; b < s->block_count; b++) {
        const recap_block *blk = &s->blocks[b];
        int off = b == start.block ? start.offset : 0;
        char *text = s->recap_layout + blk->start + off;
        int indent = blk->type == BLOCK_BULLET ? recap_px(s, 20) : 0;
        int x = c->x + indent, w = c->w - indent, h;

        if (y != c->y) y += recap_px(s, blk->type == BLOCK_HEADING ? 30 : 14);
        SetFont(block_font(s, blk->type), blk->type == BLOCK_NOTE ? DGRAY : BLACK);
        h = TextRectHeight(w, text, flags);
        if (blk->type == BLOCK_HEADING) {
            /* Keep a heading together with at least one line of its text. */
            if (y != c->y && y + h + recap_px(s, 8) + line_h > bottom) {
                next->block = b;
                next->offset = 0;
                return 1;
            }
            DrawTextRect(x, y, w, h, text, flags);
            y += h + recap_px(s, 8);
            continue;
        }
        if (y + h <= bottom) {
            DrawTextRect(x, y, w, h, text, flags);
            y += h;
            continue;
        }
        if (bottom - y < line_h) {
            next->block = b;
            next->offset = off;
            return 1;
        }
        {
            char *rest = DrawTextRect(x, y, w, bottom - y, text, flags);
            if (!rest || !*rest) {
                y = bottom;
                continue;
            }
            next->block = b;
            next->offset = off + (int)(rest - text);
            if (rest == text && y == c->y) { /* nothing fits: skip, never loop */
                next->block = b + 1;
                next->offset = 0;
            }
            return 1;
        }
    }
    return 0;
}

/* Page starts are found by laying out (into the frame buffer, cleared after
 * each page) until the text ends. */
static void paginate(recap_screen *s)
{
    recap_page cur = {0, 0}, nxt;
    s->page_count = 0;
    s->page = 0;
    for (;;) {
        s->pages[s->page_count++] = cur;
        if (s->page_count >= RECAP_MAX_PAGES) break;
        FillArea(s->content.x, s->content.y, s->content.w, s->content.h, WHITE);
        if (!recap_layout_page(s, cur, &nxt)) break;
        cur = nxt;
    }
}

void recap_layout_prepare(recap_screen *s)
{
    build_blocks(s);
    paginate(s);
}
