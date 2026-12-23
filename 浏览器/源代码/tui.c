#include "nectar.h"

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* --------------------------------------------------------------------- */
/* Palette                                                               */
/* --------------------------------------------------------------------- */

enum {
    ST_BASE = 0,
    ST_HEADER,
    ST_HEADER_ACCENT,
    ST_HEADER_MUTED,
    ST_TABS,
    ST_TAB_ACTIVE,
    ST_ADDRESS,
    ST_HEADER_LINE,
    ST_PANEL,
    ST_PANEL_MUTED,
    ST_PANEL_ACCENT,
    ST_PANEL_GREEN,
    ST_PANEL_RED,
    ST_PANEL_BLUE,
    ST_PANEL_PURPLE,
    ST_PANEL_TITLE,
    ST_PANEL_HEAD,
    ST_PANEL_CODE,
    ST_PANEL_COMMENT,
    ST_OUTPUT,
    ST_OUTPUT_TITLE,
    ST_OUTPUT_MUTED,
    ST_OUTPUT_RED,
    ST_STATUS,
    ST_STATUS_MUTED,
    ST_STATUS_ACCENT,
    ST_COUNT
};

typedef struct StyleDef {
    unsigned char fg[3];
    unsigned char bg[3];
    bool bold;
} StyleDef;

static const StyleDef STYLES[ST_COUNT] = {
    [ST_BASE] = {{0xe6, 0xed, 0xf3}, {0x0b, 0x0f, 0x14}, false},
    [ST_HEADER] = {{0xe6, 0xed, 0xf3}, {0x11, 0x18, 0x23}, false},
    [ST_HEADER_ACCENT] = {{0xf2, 0xc1, 0x4e}, {0x11, 0x18, 0x23}, true},
    [ST_HEADER_MUTED] = {{0x8b, 0x94, 0x9e}, {0x11, 0x18, 0x23}, false},
    [ST_TABS] = {{0x8b, 0x94, 0x9e}, {0x16, 0x1d, 0x27}, false},
    [ST_TAB_ACTIVE] = {{0xf2, 0xc1, 0x4e}, {0x2a, 0x24, 0x18}, true},
    [ST_ADDRESS] = {{0x9c, 0xc4, 0xd9}, {0x0f, 0x15, 0x1e}, false},
    [ST_HEADER_LINE] = {{0x30, 0x3a, 0x48}, {0x0b, 0x0f, 0x14}, false},
    [ST_PANEL] = {{0xdb, 0xe3, 0xec}, {0x11, 0x16, 0x1e}, false},
    [ST_PANEL_MUTED] = {{0x8b, 0x94, 0x9e}, {0x11, 0x16, 0x1e}, false},
    [ST_PANEL_ACCENT] = {{0xf2, 0xc1, 0x4e}, {0x11, 0x16, 0x1e}, true},
    [ST_PANEL_GREEN] = {{0x7e, 0xe7, 0x87}, {0x11, 0x16, 0x1e}, false},
    [ST_PANEL_RED] = {{0xff, 0x7b, 0x72}, {0x11, 0x16, 0x1e}, false},
    [ST_PANEL_BLUE] = {{0x79, 0xc0, 0xff}, {0x11, 0x16, 0x1e}, false},
    [ST_PANEL_PURPLE] = {{0xd2, 0xa8, 0xff}, {0x11, 0x16, 0x1e}, false},
    [ST_PANEL_TITLE] = {{0xf2, 0xc1, 0x4e}, {0x11, 0x16, 0x1e}, true},
    [ST_PANEL_HEAD] = {{0xff, 0xff, 0xff}, {0x11, 0x16, 0x1e}, true},
    [ST_PANEL_CODE] = {{0xc9, 0xd1, 0xd9}, {0x11, 0x16, 0x1e}, false},
    [ST_PANEL_COMMENT] = {{0x7d, 0x85, 0x90}, {0x11, 0x16, 0x1e}, false},
    [ST_OUTPUT] = {{0xdb, 0xe3, 0xec}, {0x09, 0x0d, 0x12}, false},
    [ST_OUTPUT_TITLE] = {{0xf2, 0xc1, 0x4e}, {0x09, 0x0d, 0x12}, true},
    [ST_OUTPUT_MUTED] = {{0x6e, 0x76, 0x81}, {0x09, 0x0d, 0x12}, false},
    [ST_OUTPUT_RED] = {{0xff, 0x7b, 0x72}, {0x09, 0x0d, 0x12}, false},
    [ST_STATUS] = {{0xb7, 0xc0, 0xca}, {0x16, 0x1d, 0x27}, false},
    [ST_STATUS_MUTED] = {{0x8b, 0x94, 0x9e}, {0x16, 0x1d, 0x27}, false},
    [ST_STATUS_ACCENT] = {{0xf2, 0xc1, 0x4e}, {0x16, 0x1d, 0x27}, true},
};

/* --------------------------------------------------------------------- */
/* Unicode display widths                                                */
/* --------------------------------------------------------------------- */

static bool is_zero_width(uint32_t cp) {
    if (cp == 0x200Bu || cp == 0x200Cu || cp == 0x200Du || cp == 0xFEFFu)
        return true;
    if ((cp >= 0x0300u && cp <= 0x036Fu) || (cp >= 0x0483u && cp <= 0x0489u) ||
        (cp >= 0x0591u && cp <= 0x05BDu) || cp == 0x05BFu ||
        (cp >= 0x05C1u && cp <= 0x05C2u) || (cp >= 0x05C4u && cp <= 0x05C5u) ||
        cp == 0x05C7u || (cp >= 0x0610u && cp <= 0x061Au) ||
        (cp >= 0x064Bu && cp <= 0x065Fu) || cp == 0x0670u ||
        (cp >= 0x06D6u && cp <= 0x06DCu) || (cp >= 0x06DFu && cp <= 0x06E4u) ||
        (cp >= 0x06E7u && cp <= 0x06E8u) || (cp >= 0x06EAu && cp <= 0x06EDu) ||
        (cp >= 0x0711u && cp <= 0x0711u) || (cp >= 0x0730u && cp <= 0x074Au) ||
        (cp >= 0x07A6u && cp <= 0x07B0u) || (cp >= 0x07EBu && cp <= 0x07F3u) ||
        (cp >= 0x0816u && cp <= 0x0819u) || (cp >= 0x081Bu && cp <= 0x0823u) ||
        (cp >= 0x0825u && cp <= 0x0827u) || (cp >= 0x0829u && cp <= 0x082Du) ||
        (cp >= 0x0859u && cp <= 0x085Bu) || (cp >= 0x08D3u && cp <= 0x0902u) ||
        (cp >= 0x093Au && cp <= 0x093Cu) || (cp >= 0x0941u && cp <= 0x0948u) ||
        (cp >= 0x094Du && cp <= 0x094Du) || (cp >= 0x0951u && cp <= 0x0957u) ||
        (cp >= 0x0962u && cp <= 0x0963u) || cp == 0x0981u ||
        (cp >= 0x09BCu && cp <= 0x09BCu) || (cp >= 0x09C1u && cp <= 0x09C4u) ||
        cp == 0x09CDu || (cp >= 0x09E2u && cp <= 0x09E3u) ||
        (cp >= 0x0A01u && cp <= 0x0A02u) || cp == 0x0A3Cu ||
        (cp >= 0x0A41u && cp <= 0x0A42u) || (cp >= 0x0A47u && cp <= 0x0A48u) ||
        (cp >= 0x0A4Bu && cp <= 0x0A4Du) || cp == 0x0A51u ||
        (cp >= 0x0A70u && cp <= 0x0A71u) || cp == 0x0A75u ||
        (cp >= 0x0A81u && cp <= 0x0A82u) || cp == 0x0ABCu ||
        (cp >= 0x0AC1u && cp <= 0x0AC5u) || (cp >= 0x0AC7u && cp <= 0x0AC8u) ||
        cp == 0x0ACDu || (cp >= 0x0AE2u && cp <= 0x0AE3u) ||
        (cp >= 0x0B01u && cp <= 0x0B01u) || cp == 0x0B3Cu ||
        cp == 0x0B3Fu || (cp >= 0x0B41u && cp <= 0x0B44u) ||
        (cp >= 0x0B4Du && cp <= 0x0B4Du) || (cp >= 0x0B56u && cp <= 0x0B56u) ||
        (cp >= 0x0B62u && cp <= 0x0B63u) || cp == 0x0B82u ||
        cp == 0x0BC0u || cp == 0x0BCDu || (cp >= 0x0C00u && cp <= 0x0C00u) ||
        (cp >= 0x0C3Eu && cp <= 0x0C40u) || (cp >= 0x0C46u && cp <= 0x0C48u) ||
        (cp >= 0x0C4Au && cp <= 0x0C4Du) || (cp >= 0x0C55u && cp <= 0x0C56u) ||
        (cp >= 0x0C62u && cp <= 0x0C63u) || cp == 0x0C81u || cp == 0x0CBCu ||
        cp == 0x0CCDu || (cp >= 0x0D00u && cp <= 0x0D01u) ||
        cp == 0x0D3Bu || cp == 0x0D3Cu || (cp >= 0x0D41u && cp <= 0x0D44u) ||
        cp == 0x0D4Du || (cp >= 0x0D62u && cp <= 0x0D63u) || cp == 0x0DCAu ||
        (cp >= 0x0DD2u && cp <= 0x0DD4u) || cp == 0x0DD6u || cp == 0x0E31u ||
        (cp >= 0x0E34u && cp <= 0x0E3Au) || (cp >= 0x0E47u && cp <= 0x0E4Eu) ||
        cp == 0x0EB1u || (cp >= 0x0EB4u && cp <= 0x0EBCu) ||
        (cp >= 0x0EC8u && cp <= 0x0ECDu) || (cp >= 0x0F18u && cp <= 0x0F19u) ||
        cp == 0x0F35u || cp == 0x0F37u || cp == 0x0F39u ||
        (cp >= 0x0F71u && cp <= 0x0F7Eu) || (cp >= 0x0F80u && cp <= 0x0F84u) ||
        (cp >= 0x0F86u && cp <= 0x0F87u) || (cp >= 0x0F8Du && cp <= 0x0F97u) ||
        (cp >= 0x0F99u && cp <= 0x0FBCu) || cp == 0x0FC6u ||
        (cp >= 0x102Du && cp <= 0x103Eu) || (cp >= 0x1058u && cp <= 0x1059u) ||
        (cp >= 0x1AB0u && cp <= 0x1AFFu) || (cp >= 0x1DC0u && cp <= 0x1DFFu) ||
        (cp >= 0x20D0u && cp <= 0x20FFu) || (cp >= 0xFE20u && cp <= 0xFE2Fu) ||
        (cp >= 0xFE00u && cp <= 0xFE0Fu) ||
        (cp >= 0xFE00u && cp <= 0xFE0Fu))
        return true;
    return false;
}

static int rune_width(uint32_t cp) {
    if (cp == '\t')
        return 4;
    if (cp < 0x20u || (cp >= 0x7Fu && cp < 0xA0u))
        return 0;
    if (is_zero_width(cp))
        return 0;
    if ((cp >= 0x1100u && cp <= 0x115Fu) ||
        (cp >= 0x2E80u && cp <= 0xA4CFu) || (cp >= 0xAC00u && cp <= 0xD7A3u) ||
        (cp >= 0xF900u && cp <= 0xFAFFu) || (cp >= 0xFE10u && cp <= 0xFE19u) ||
        (cp >= 0xFE30u && cp <= 0xFE6Fu) || (cp >= 0xFF00u && cp <= 0xFF60u) ||
        (cp >= 0xFFE0u && cp <= 0xFFE6u) || (cp >= 0x1F300u && cp <= 0x1FAFFu) ||
        (cp >= 0x20000u && cp <= 0x3FFFDu))
        return 2;
    return 1;
}

static int text_width(const char *s) {
    int width = 0;
    size_t len = strlen(s), i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t n = utf8_decode(s + i, len - i, &cp);
        if (n == 0) {
            n = 1;
            cp = '?';
        }
        int w = rune_width(cp);
        if (cp == '\t')
            w = 4 - (width % 4);
        width += w;
        i += n;
    }
    return width;
}

/* --------------------------------------------------------------------- */
/* Character grid                                                        */
/* --------------------------------------------------------------------- */

#define CELL_TEXT_MAX 40

typedef struct Cell {
    char text[CELL_TEXT_MAX];
    unsigned char len;
    unsigned char width;
    unsigned char style;
} Cell;

typedef struct Grid {
    int w, h;
    Cell *cells;
} Grid;

static void grid_init(Grid *g, int w, int h) {
    g->w = w;
    g->h = h;
    g->cells = xcalloc((size_t)w * (size_t)h, sizeof(Cell));
    for (int i = 0; i < w * h; i++) {
        g->cells[i].text[0] = ' ';
        g->cells[i].len = 1;
        g->cells[i].width = 1;
        g->cells[i].style = ST_BASE;
    }
}

static void grid_free(Grid *g) {
    free(g->cells);
    g->cells = NULL;
}

static Cell *grid_at(Grid *g, int x, int y) {
    if (x < 0 || y < 0 || x >= g->w || y >= g->h)
        return NULL;
    return &g->cells[(size_t)y * (size_t)g->w + (size_t)x];
}

static void cell_blank(Cell *c, unsigned char style) {
    memset(c, 0, sizeof(*c));
    c->text[0] = ' ';
    c->len = 1;
    c->width = 1;
    c->style = style;
}

/* Remove the other half of a wide glyph before its cell is overwritten. */
static void grid_clear_owned(Grid *g, int x, int y) {
    Cell *c = grid_at(g, x, y);
    if (!c)
        return;
    if (c->width == 0 && x > 0) {
        Cell *left = grid_at(g, x - 1, y);
        if (left)
            cell_blank(left, ST_BASE);
    } else if (c->width == 2 && x + 1 < g->w) {
        Cell *right = grid_at(g, x + 1, y);
        if (right)
            cell_blank(right, ST_BASE);
    }
}

static void grid_fill(Grid *g, int x, int y, int w, int h,
                      unsigned char style) {
    for (int yy = y; yy < y + h; yy++) {
        for (int xx = x; xx < x + w; xx++) {
            Cell *c = grid_at(g, xx, yy);
            if (c)
                cell_blank(c, style);
        }
    }
}

/* Draw one line of text clipped to [x, limit). Returns the column after
 * the last visible cell. */
static int grid_put(Grid *g, int x, int y, int limit, const char *text,
                    unsigned char style) {
    if (!text || y < 0 || y >= g->h || x >= limit || limit > g->w)
        limit = limit > g->w ? g->w : limit;
    if (x < 0)
        x = 0;
    size_t len = strlen(text), i = 0;
    int cx = x;
    while (i < len && cx < limit) {
        uint32_t cp = 0;
        size_t n = utf8_decode(text + i, len - i, &cp);
        if (n == 0) {
            cp = '?';
            n = 1;
        }
        if (cp == '\t') {
            int spaces = 4 - (cx % 4);
            for (int k = 0; k < spaces && cx < limit; k++, cx++) {
                Cell *c = grid_at(g, cx, y);
                if (!c)
                    continue;
                grid_clear_owned(g, cx, y);
                c = grid_at(g, cx, y);
                cell_blank(c, style);
            }
            i += n;
            continue;
        }
        if (n == 1 && ((unsigned char)text[i] < 0x20u ||
                       (unsigned char)text[i] == 0x7Fu)) {
            cp = ' ';
        }
        int cw = rune_width(cp);
        if (cw == 0) {
            /* A combining mark belongs to the preceding base glyph. */
            if (cx > x) {
                int base_x = cx - 1;
                Cell *left = grid_at(g, base_x, y);
                if (left && left->width == 0 && base_x > 0)
                    left = grid_at(g, base_x - 1, y);
                if (left && left->width > 0 &&
                    (size_t)left->len + n < CELL_TEXT_MAX) {
                    memcpy(left->text + left->len, text + i, n);
                    left->len = (unsigned char)(left->len + n);
                    left->text[left->len] = '\0';
                }
            }
            i += n;
            continue;
        }
        if (cw == 1 && cx >= limit)
            break;
        if (cw == 2 && cx + 1 >= limit)
            break;
        grid_clear_owned(g, cx, y);
        Cell *c = grid_at(g, cx, y);
        if (!c)
            break;
        cell_blank(c, style);
        if (n >= CELL_TEXT_MAX)
            n = CELL_TEXT_MAX - 1;
        memcpy(c->text, text + i, n);
        c->text[n] = '\0';
        c->len = (unsigned char)n;
        c->width = (unsigned char)cw;
        if (cw == 2) {
            Cell *right = grid_at(g, cx + 1, y);
            if (right) {
                grid_clear_owned(g, cx + 1, y);
                right = grid_at(g, cx + 1, y);
                memset(right, 0, sizeof(*right));
                right->style = style;
            }
        }
        cx += cw;
        i += n;
    }
    return cx;
}

static void grid_putf(Grid *g, int x, int y, int limit,
                      unsigned char style, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n < 0) {
        va_end(ap);
        return;
    }
    char *buf = xmalloc((size_t)n + 1);
    vsnprintf(buf, (size_t)n + 1, fmt, ap);
    va_end(ap);
    grid_put(g, x, y, limit, buf, style);
    free(buf);
}

/* --------------------------------------------------------------------- */
/* Wrapped text                                                          */
/* --------------------------------------------------------------------- */

typedef struct LineList {
    char **items;
    size_t len, cap;
} LineList;

static void linelist_push(LineList *ll, const char *s, size_t n) {
    if (ll->len == ll->cap) {
        ll->cap = ll->cap ? ll->cap * 2 : 8;
        ll->items = xrealloc(ll->items, ll->cap * sizeof(char *));
    }
    ll->items[ll->len++] = xstrndup(s, n);
}

static void linelist_free(LineList *ll) {
    for (size_t i = 0; i < ll->len; i++)
        free(ll->items[i]);
    free(ll->items);
    memset(ll, 0, sizeof(*ll));
}

static void wrap_logical_line(LineList *ll, const char *s, size_t n,
                              int width) {
    if (width < 1)
        width = 1;
    StrBuf cur;
    sb_init(&cur);
    int cols = 0;
    size_t i = 0;
    while (i < n) {
        uint32_t cp = 0;
        size_t step = utf8_decode(s + i, n - i, &cp);
        if (step == 0) {
            cp = '?';
            step = 1;
        }
        if (cp == '\r') {
            i += step;
            continue;
        }
        if (cp == '\t') {
            int spaces = 4 - (cols % 4);
            for (int k = 0; k < spaces; k++) {
                if (cols >= width) {
                    linelist_push(ll, cur.data ? cur.data : "", cur.len);
                    sb_clear(&cur);
                    cols = 0;
                }
                sb_addc(&cur, ' ');
                cols++;
            }
            i += step;
            continue;
        }
        if (step == 1 && ((unsigned char)s[i] < 0x20u ||
                          (unsigned char)s[i] == 0x7Fu))
            cp = ' ';
        int w = rune_width(cp);
        if (w == 0) {
            sb_addn(&cur, s + i, step);
            i += step;
            continue;
        }
        if (cols + w > width) {
            linelist_push(ll, cur.data ? cur.data : "", cur.len);
            sb_clear(&cur);
            cols = 0;
        }
        sb_addn(&cur, s + i, step);
        cols += w;
        i += step;
    }
    linelist_push(ll, cur.data ? cur.data : "", cur.len);
    sb_free(&cur);
}

static void wrap_text(const char *text, int width, LineList *ll) {
    memset(ll, 0, sizeof(*ll));
    if (!text || !*text)
        return;
    size_t len = strlen(text), start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || text[i] == '\n') {
            wrap_logical_line(ll, text + start, i - start, width);
            if (i == len)
                break;
            start = i + 1;
        }
    }
}

static void grid_draw_wrapped(Grid *g, int x, int y, int w, int h,
                              const char *text, unsigned char style,
                              bool from_bottom) {
    if (w <= 0 || h <= 0)
        return;
    LineList ll;
    wrap_text(text, w, &ll);
    size_t start = 0;
    if (ll.len > (size_t)h)
        start = from_bottom ? ll.len - (size_t)h : 0;
    size_t end = from_bottom ? ll.len : (start + (size_t)h < ll.len
                                              ? start + (size_t)h
                                              : ll.len);
    for (size_t i = start; i < end; i++)
        grid_put(g, x, y + (int)(i - start), x + w, ll.items[i], style);
    linelist_free(&ll);
}

/* --------------------------------------------------------------------- */
/* Panels                                                                */
/* --------------------------------------------------------------------- */

static void draw_panel(Grid *g, int x, int y, int w, int h, const char *title,
                       unsigned char fill, unsigned char title_style,
                       unsigned char border) {
    if (w < 2 || h < 2)
        return;
    grid_fill(g, x, y, w, h, fill);
    /* frame */
    grid_put(g, x, y, x + w, "╭", border);
    grid_put(g, x + w - 1, y, x + w, "╮", border);
    grid_put(g, x, y + h - 1, x + w, "╰", border);
    grid_put(g, x + w - 1, y + h - 1, x + w, "╯", border);
    for (int xx = x + 1; xx < x + w - 1; xx++) {
        grid_put(g, xx, y, xx + 1, "─", border);
        grid_put(g, xx, y + h - 1, xx + 1, "─", border);
    }
    for (int yy = y + 1; yy < y + h - 1; yy++) {
        grid_put(g, x, yy, x + 1, "│", border);
        grid_put(g, x + w - 1, yy, x + w, "│", border);
    }
    if (title && *title && w > 6) {
        StrBuf tb;
        sb_init(&tb);
        sb_add(&tb, " ");
        sb_add(&tb, title);
        sb_add(&tb, " ");
        grid_put(g, x + 1, y, x + w - 1, tb.data, title_style);
        sb_free(&tb);
    }
}

/* --------------------------------------------------------------------- */
/* Views and URL routing                                                 */
/* --------------------------------------------------------------------- */

enum { VIEW_WORKSPACE = 0, VIEW_AGENDA, VIEW_DETAILS, VIEW_GUIDE,
       VIEW_COUNT };

static const char *const VIEW_NAMES[VIEW_COUNT] = {
    "कार्यक्षेत्र", "अजेंडा", "विवरण", "मार्गदर्शन"
};

static int view_from_text(const char *text) {
    if (!text)
        return -1;
    if (strcmp(text, "1") == 0 || strcmp(text, "कार्यक्षेत्र") == 0 ||
        strcmp(text, "workspace") == 0 || strcmp(text, "editor") == 0)
        return VIEW_WORKSPACE;
    if (strcmp(text, "2") == 0 || strcmp(text, "अजेंडा") == 0 ||
        strcmp(text, "agenda") == 0)
        return VIEW_AGENDA;
    if (strcmp(text, "3") == 0 || strcmp(text, "विवरण") == 0 ||
        strcmp(text, "details") == 0 || strcmp(text, "detail") == 0)
        return VIEW_DETAILS;
    if (strcmp(text, "4") == 0 || strcmp(text, "मार्गदर्शन") == 0 ||
        strcmp(text, "guide") == 0 || strcmp(text, "help") == 0)
        return VIEW_GUIDE;
    return -1;
}

static bool starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* Returns -1 for an unknown URL, otherwise a view index. */
static int url_to_view(const char *url) {
    if (!url || !starts_with(url, "nectar://"))
        return -1;
    const char *p = url + strlen("nectar://");
    if (*p == '\0')
        return -1;
    const char *niyam = "नियम";
    if (!starts_with(p, niyam))
        return view_from_text(p);
    p += strlen(niyam);
    if (*p == '\0')
        return VIEW_WORKSPACE;
    if (*p == '/') {
        p++;
        if (*p == '\0' || *p == '?')
            return VIEW_WORKSPACE;
        const char *end = strchr(p, '?');
        char *part = end ? xstrndup(p, (size_t)(end - p)) : xstrdup(p);
        int v = view_from_text(part);
        free(part);
        return v;
    }
    if (*p == '?') {
        p++;
        int found = VIEW_WORKSPACE;
        while (*p) {
            const char *end = strchr(p, '&');
            size_t seg_len = end ? (size_t)(end - p) : strlen(p);
            const char *hz = "दृश्य=";
            size_t prefix_len = strlen(hz);
            const char *value = NULL;
            if (seg_len >= prefix_len && strncmp(p, hz, prefix_len) == 0) {
                value = p + prefix_len;
            } else if (seg_len >= 5 && strncmp(p, "view=", 5) == 0) {
                value = p + 5;
            }
            if (value) {
                size_t vlen = seg_len - (size_t)(value - p);
                char *part = xstrndup(value, vlen);
                int v = view_from_text(part);
                free(part);
                if (v < 0)
                    return -1;
                found = v;
            }
            if (!end)
                break;
            p = end + 1;
        }
        return found;
    }
    return -1;
}

/* --------------------------------------------------------------------- */
/* Application state and commands                                        */
/* --------------------------------------------------------------------- */

typedef struct TuiApp {
    char *source;
    size_t source_len;
    char *example_name;
    char *status;
    Report report;
    bool has_report;
    int view;
    int history[64];
    int hist_len;
    int hist_pos;
} TuiApp;

static void set_status(TuiApp *app, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    char *buf = xmalloc((size_t)(n > 0 ? n : 0) + 1);
    if (n > 0)
        vsnprintf(buf, (size_t)n + 1, fmt, ap);
    else
        buf[0] = '\0';
    va_end(ap);
    free(app->status);
    app->status = buf;
}

static int source_line_count(const char *src, size_t len) {
    if (!src || len == 0)
        return 0;
    int n = 1;
    for (size_t i = 0; i < len; i++)
        if (src[i] == '\n' && i + 1 < len)
            n++;
    return n;
}

static void app_forget_report(TuiApp *app) {
    if (app->has_report) {
        report_free(&app->report);
        app->has_report = false;
    }
}

static void app_run(TuiApp *app) {
    app_forget_report(app);
    execute_source(app->source ? app->source : "",
                   app->source ? app->source_len : 0, &app->report);
    app->has_report = true;
    int lines = source_line_count(app->source, app->source_len);
    if (app->report.ok)
        set_status(app, "चलाया · %d पंक्तियाँ · %zu चक्र · %ld ms", lines,
                   app->report.rounds, app->report.elapsed_ms);
    else
        set_status(app, "त्रुटि · पंक्ति %d · %ld ms",
                   app->report.error_line, app->report.elapsed_ms);
}

static void app_set_source(TuiApp *app, const char *src, size_t len,
                           const char *name) {
    free(app->source);
    app->source = xstrndup(src ? src : "", len);
    app->source_len = len;
    free(app->example_name);
    app->example_name = xstrdup(name ? name : "नियम.nct");
    app_forget_report(app);
}

static void app_init(TuiApp *app, int initial_view) {
    memset(app, 0, sizeof(*app));
    size_t n = 0;
    const Example *examples = embedded_examples(&n);
    app->status = xstrdup("");
    app->view = initial_view;
    app->history[0] = initial_view;
    app->hist_len = 1;
    app->hist_pos = 0;
    if (n > 0)
        app_set_source(app, examples[0].source, examples[0].source_len,
                       examples[0].name);
    else
        app_set_source(app, "", 0, "नियम.nct");
    app_run(app);
    char *old = xstrdup(app->status);
    set_status(app, "तैयार · %s · %s", app->example_name, old);
    free(old);
}

static void app_free(TuiApp *app) {
    free(app->source);
    free(app->example_name);
    free(app->status);
    app_forget_report(app);
    memset(app, 0, sizeof(*app));
}

static bool app_load_example(TuiApp *app, int number) {
    size_t n = 0;
    const Example *examples = embedded_examples(&n);
    if (number < 1 || (size_t)number > n)
        return false;
    app_set_source(app, examples[number - 1].source,
                   examples[number - 1].source_len,
                   examples[number - 1].name);
    app_run(app);
    char *old = xstrdup(app->status);
    set_status(app, "उदाहरण %d: %s · %s", number, app->example_name, old);
    free(old);
    return true;
}

static void app_navigate(TuiApp *app, int view) {
    if (view < 0 || view >= VIEW_COUNT)
        return;
    if (app->view != view) {
        app->hist_len = app->hist_pos + 1;
        if (app->hist_len < 64) {
            app->history[app->hist_len++] = view;
            app->hist_pos = app->hist_len - 1;
        } else {
            memmove(app->history, app->history + 1,
                    sizeof(app->history[0]) * 63);
            app->history[63] = view;
            app->hist_len = 64;
            app->hist_pos = 63;
        }
    }
    app->view = view;
}

static void app_show_view(TuiApp *app, int view) {
    app_navigate(app, view);
    set_status(app, "दृश्य: %s", VIEW_NAMES[view]);
}

/* Read an edited source until :अंत or EOF. Returns true when the editor
 * consumed at least something (an explicit :अंत also counts). */
static bool read_edit_source(char **out, size_t *out_len, int *out_lines) {
    fputs("संपादन मोड — स्रोत लिखें; अंत में :अंत लिखें।\n", stdout);
    fflush(stdout);
    StrBuf sb;
    sb_init(&sb);
    int lines = 0;
    char *line = NULL;
    size_t cap = 0;
    for (;;) {
        fputs("संपादन› ", stdout);
        fflush(stdout);
        ssize_t n = getline(&line, &cap, stdin);
        if (n < 0)
            break;
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        char *copy = xstrdup(line);
        char *p = copy;
        while (*p == ' ' || *p == '\t')
            p++;
        char *end = p + strlen(p);
        while (end > p &&
               (end[-1] == ' ' || end[-1] == '\t'))
            end--;
        *end = '\0';
        bool stop = strcmp(p, ":अंत") == 0;
        free(copy);
        if (stop)
            break;
        sb_addn(&sb, line, (size_t)n);
        sb_addc(&sb, '\n');
        lines++;
    }
    free(line);
    *out = sb_take(&sb);
    *out_len = strlen(*out);
    *out_lines = lines;
    return true;
}

static char *trim_ascii(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    char *end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\r' || end[-1] == '\n'))
        end--;
    *end = '\0';
    return s;
}

/* Returns false to leave the interactive loop. */
static bool handle_command(TuiApp *app, const char *raw) {
    char *copy = xstrdup(raw ? raw : "");
    char *cmd = trim_ascii(copy);
    if (!*cmd) {
        free(copy);
        return true;
    }
    if (strcmp(cmd, "बाहर") == 0 || strcmp(cmd, "बंद") == 0 ||
        strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0 ||
        strcmp(cmd, "q") == 0) {
        free(copy);
        return false;
    }
    if (strcmp(cmd, "चलाओ") == 0 || strcmp(cmd, "run") == 0) {
        app_run(app);
        free(copy);
        return true;
    }
    if (strcmp(cmd, "साफ़") == 0 || strcmp(cmd, "clear") == 0) {
        app_set_source(app, "", 0, "नियम.nct");
        set_status(app, "साफ़ किया गया");
        free(copy);
        return true;
    }
    if (strcmp(cmd, "मदद") == 0 || strcmp(cmd, "help") == 0) {
        app_show_view(app, VIEW_GUIDE);
        free(copy);
        return true;
    }
    if (strcmp(cmd, "संपादन") == 0 || strcmp(cmd, "edit") == 0) {
        char *src = NULL;
        size_t len = 0;
        int lines = 0;
        read_edit_source(&src, &len, &lines);
        app_set_source(app, src, len, "नियम.nct");
        set_status(app, "संपादन: %d पंक्तियाँ", lines);
        free(src);
        free(copy);
        return true;
    }
    if (starts_with(cmd, "उदाहरण") || starts_with(cmd, "example")) {
        bool hi = starts_with(cmd, "उदाहरण");
        char *arg = trim_ascii(cmd + (hi ? strlen("उदाहरण") : strlen("example")));
        size_t n = 0;
        embedded_examples(&n);
        char *end = NULL;
        errno = 0;
        long num = *arg ? strtol(arg, &end, 10) : 0;
        if (*arg == '\0' || errno || !end || *end || num < 1 ||
            (size_t)num > n) {
            set_status(app, "अमान्य उदाहरण '%s'; 1–%zu चुनें", arg, n);
        } else {
            app_load_example(app, (int)num);
        }
        free(copy);
        return true;
    }
    if (starts_with(cmd, "दृश्य") || starts_with(cmd, "view")) {
        bool hi = starts_with(cmd, "दृश्य");
        char *arg = trim_ascii(cmd + (hi ? strlen("दृश्य") : strlen("view")));
        int v = view_from_text(arg);
        if (v < 0) {
            set_status(app, "अज्ञात दृश्य '%s'; 1–%d चुनें", arg,
                       VIEW_COUNT);
        } else {
            app_show_view(app, v);
        }
        free(copy);
        return true;
    }
    if (starts_with(cmd, "जाओ") || starts_with(cmd, "go")) {
        bool hi = starts_with(cmd, "जाओ");
        char *arg = trim_ascii(cmd + (hi ? strlen("जाओ") : strlen("go")));
        if (*arg == '\0') {
            set_status(app, "जाओ: nectar://नियम?दृश्य=… जैसा पता दें");
        } else {
            int v = url_to_view(arg);
            if (v < 0)
                v = view_from_text(arg);
            if (v < 0)
                set_status(app, "अज्ञात पता '%s' — nectar://नियम?दृश्य=…",
                           arg);
            else
                app_show_view(app, v);
        }
        free(copy);
        return true;
    }
    if (strcmp(cmd, "पीछे") == 0 || strcmp(cmd, "back") == 0) {
        if (app->hist_pos > 0) {
            app->hist_pos--;
            app->view = app->history[app->hist_pos];
            set_status(app, "पीछे: %s", VIEW_NAMES[app->view]);
        } else {
            set_status(app, "पीछे: कोई इतिहास नहीं");
        }
        free(copy);
        return true;
    }
    if (strcmp(cmd, "आगे") == 0 || strcmp(cmd, "forward") == 0) {
        if (app->hist_pos + 1 < app->hist_len) {
            app->hist_pos++;
            app->view = app->history[app->hist_pos];
            set_status(app, "आगे: %s", VIEW_NAMES[app->view]);
        } else {
            set_status(app, "आगे: कोई इतिहास नहीं");
        }
        free(copy);
        return true;
    }
    set_status(app, "अज्ञात आदेश '%s' — मदद देखें", cmd);
    free(copy);
    return true;
}

/* --------------------------------------------------------------------- */
/* Renders of individual panels                                          */
/* --------------------------------------------------------------------- */

static char *report_output_for_display(const TuiApp *app, bool *is_error,
                                       bool *is_empty) {
    *is_error = false;
    *is_empty = false;
    if (!app->has_report) {
        *is_empty = true;
        return xstrdup("");
    }
    if (!app->report.ok) {
        *is_error = true;
        LangError err = {app->report.error_line, app->report.error_msg};
        return lang_error_text(&err);
    }
    if (!app->report.output || app->report.output[0] == '\0') {
        *is_empty = true;
        return xstrdup("");
    }
    return xstrdup(app->report.output);
}

static void draw_output(Grid *g, int x, int y, int w, int h,
                        const TuiApp *app) {
    if (w < 2 || h < 2)
        return;
    draw_panel(g, x, y, w, h, "निर्गम", ST_OUTPUT, ST_OUTPUT_TITLE,
               ST_OUTPUT_MUTED);
    bool is_err = false, is_empty = false;
    char *text = report_output_for_display(app, &is_err, &is_empty);
    unsigned char style = is_err ? ST_OUTPUT_RED : ST_OUTPUT;
    if (is_empty) {
        grid_put(g, x + 2, y + 1, x + w - 1,
                 "अभी कोई निर्गम नहीं — चलाओ चलाएँ।", ST_OUTPUT_MUTED);
        if (h > 3)
            grid_put(g, x + 2, y + 2, x + w - 1,
                     "कोई त्रुटि नहीं।", ST_OUTPUT_MUTED);
    } else {
        grid_draw_wrapped(g, x + 2, y + 1, w - 4, h - 2, text, style, true);
    }
    free(text);
}

static int fired_count(const Report *r, const char *rule) {
    int n = 0;
    for (size_t i = 0; i < r->firing_len; i++)
        if (strcmp(r->firings[i].rule, rule) == 0)
            n++;
    return n;
}

static void draw_facts_panel(Grid *g, int x, int y, int w, int h,
                             const TuiApp *app) {
    char title[96];
    size_t count = app->has_report ? app->report.fact_len : 0;
    snprintf(title, sizeof title, "तथ्य आधार · %zu", count);
    draw_panel(g, x, y, w, h, title, ST_PANEL, ST_PANEL_TITLE, ST_PANEL_ACCENT);
    if (w < 5 || h < 3)
        return;
    int lines = h - 2;
    if (!app->has_report || count == 0) {
        grid_put(g, x + 2, y + 1, x + w - 1, "अभी कोई तथ्य नहीं।",
                 ST_PANEL_MUTED);
        return;
    }
    int shown = 0;
    size_t max = (size_t)lines;
    for (size_t i = 0; i < count && shown < lines; i++) {
        if (count > max && shown == lines - 1 && count > (size_t)shown + 1) {
            grid_putf(g, x + 2, y + 1 + shown, x + w - 1, ST_PANEL_MUTED,
                      "… +%zu और", count - (size_t)shown);
            break;
        }
        const FactInfo *f = &app->report.facts[i];
        grid_put(g, x + 2, y + 1 + shown, x + w - 1,
                 f->derived ? "+" : "·",
                 f->derived ? ST_PANEL_GREEN : ST_PANEL_MUTED);
        grid_put(g, x + 4, y + 1 + shown, x + w - 1, f->text, ST_PANEL);
        shown++;
    }
}

static void draw_rules_panel(Grid *g, int x, int y, int w, int h,
                             const TuiApp *app) {
    char title[96];
    size_t count = app->has_report ? app->report.rule_len : 0;
    snprintf(title, sizeof title, "नियम पुस्तिका · %zu", count);
    draw_panel(g, x, y, w, h, title, ST_PANEL, ST_PANEL_TITLE, ST_PANEL_ACCENT);
    if (w < 5 || h < 3)
        return;
    if (!app->has_report || count == 0) {
        grid_put(g, x + 2, y + 1, x + w - 1, "अभी कोई नियम नहीं।",
                 ST_PANEL_MUTED);
        return;
    }
    int y_line = y + 1;
    int end_y = y + h - 1;
    for (size_t i = 0; i < count && y_line < end_y; i++) {
        const RuleInfo *r = &app->report.rules[i];
        grid_putf(g, x + 2, y_line, x + w - 1, ST_PANEL_ACCENT,
                  "▸ %s", r->name);
        int fired = fired_count(&app->report, r->name);
        if (fired > 0 && w > 16) {
            char badge[24];
            snprintf(badge, sizeof badge, " ×%d ", fired);
            int bw = text_width(badge);
            grid_put(g, x + w - 1 - bw, y_line, x + w - 1, badge,
                     ST_PANEL_GREEN);
        }
        y_line++;
        if (y_line < end_y) {
            grid_put(g, x + 4, y_line, x + w - 1, r->when, ST_PANEL_MUTED);
            y_line++;
        }
    }
}

static void draw_agenda_body(Grid *g, int x, int y, int w, int h,
                             const TuiApp *app, bool compact) {
    if (w <= 0 || h <= 0)
        return;
    if (!app->has_report || app->report.firing_len == 0) {
        grid_put(g, x, y, x + w, "अभी कोई सक्रियण नहीं — चलाओ चलाएँ।",
                 ST_PANEL_MUTED);
        return;
    }
    StrBuf text;
    sb_init(&text);
    if (compact) {
        for (size_t ii = app->report.firing_len; ii > 0; ii--) {
            const FiringInfo *f = &app->report.firings[ii - 1];
            sb_addf(&text, "R%zu  %s\n", f->round, f->rule);
            for (size_t j = 0; j < f->binding_len; j++) {
                if (j)
                    sb_add(&text, "  ");
                sb_addf(&text, "%s=%s", f->bindings[j].name,
                        f->bindings[j].value);
            }
            sb_addc(&text, '\n');
            for (size_t j = 0; j < f->effect_len; j++)
                sb_addf(&text, "  %s\n", f->effects[j]);
            sb_addc(&text, '\n');
        }
    } else {
        for (size_t i = 0; i < app->report.firing_len; i++) {
            const FiringInfo *f = &app->report.firings[i];
            sb_addf(&text, "R%zu  %s\n", f->round, f->rule);
            sb_add(&text, "  बंधन  ");
            if (f->binding_len == 0)
                sb_add(&text, "(कोई चर नहीं)");
            for (size_t j = 0; j < f->binding_len; j++) {
                if (j)
                    sb_add(&text, "  ");
                sb_addf(&text, "%s=%s", f->bindings[j].name,
                        f->bindings[j].value);
            }
            sb_addc(&text, '\n');
            for (size_t j = 0; j < f->effect_len; j++)
                sb_addf(&text, "  प्रभाव  %s\n", f->effects[j]);
            sb_addc(&text, '\n');
        }
    }
    LineList ll;
    wrap_text(text.data ? text.data : "", w, &ll);
    int total = (int)ll.len;
    int shown = total < h ? total : h;
    if (!compact && total > h && h > 1) {
        shown = h - 1;
        for (int i = 0; i < shown; i++)
            grid_put(g, x, y + i, x + w, ll.items[i], ST_PANEL);
        grid_putf(g, x, y + shown, x + w, ST_PANEL_MUTED,
                  "… %d और पंक्तियाँ (स्रोत साफ़ करके फिर चलाएँ)", total - shown);
    } else {
        for (int i = 0; i < shown; i++)
            grid_put(g, x, y + i, x + w, ll.items[i], ST_PANEL);
    }
    linelist_free(&ll);
    sb_free(&text);
}

static void draw_stats_panel(Grid *g, int x, int y, int w, int h,
                             const TuiApp *app) {
    draw_panel(g, x, y, w, h, "आँकड़े", ST_PANEL, ST_PANEL_TITLE,
               ST_PANEL_ACCENT);
    if (w < 5 || h < 3)
        return;
    int line = y + 1;
    if (!app->has_report) {
        grid_put(g, x + 2, line, x + w - 1, "अभी कोई दौड़ नहीं।",
                 ST_PANEL_MUTED);
        return;
    }
    const Report *r = &app->report;
    grid_putf(g, x + 2, line++, x + w - 1, ST_PANEL, "तथ्य %zu · नियम %zu",
              r->fact_len, r->rule_len);
    if (line < y + h - 1)
        grid_putf(g, x + 2, line++, x + w - 1, ST_PANEL,
                  "सक्रियण %zu · चक्र %zu", r->firing_len, r->rounds);
    if (line < y + h - 1)
        grid_putf(g, x + 2, line++, x + w - 1,
                  r->ok ? ST_PANEL_GREEN : ST_PANEL_RED,
                  "%s · %ld ms", r->ok ? "स्थिर" : "त्रुटि", r->elapsed_ms);
}

#include "tui_tail.inc"
