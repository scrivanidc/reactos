/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: drawing a slide
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * A slide is laid out on its 640 by 480 units and drawn at any scale: the
 * full screen show at one pixel a unit, the slide being edited smaller.
 * Text that does not fit its box is made smaller, down to half its size.
 * A picture is decoded at the size it is drawn into a DIB, kept in a small
 * cache (CACHE_BUDGET bytes of them) for the next time it is drawn.
 */

#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"

#define CACHE_ENTRIES   8
#define CACHE_BUDGET    (2560L * 1024)
#define LEVEL_INDENT    30              /* units of a level of a paragraph */
#define FONT_FACE       L"Tahoma"

typedef struct BOXES
{
    RECT title, text, picture;
    int title_valign;           /* 0 top, 1 center, 2 bottom */
    UINT title_align;           /* DT_LEFT or DT_CENTER */
    UINT text_align;
    int title_size;
    const int *text_sizes;
    int text_bullets;
    int grow;                   /* the picture may be shown larger than it is */
    int show_text;
} BOXES;

static const int content_sizes[MAX_LEVEL + 1] = { 26, 22, 20, 18, 16 };
static const int subtitle_sizes[MAX_LEVEL + 1] = { 24, 22, 20, 18, 16 };

typedef struct CACHED
{
    int used, failed;
    int picture, w, h;
    unsigned long bg;
    HBITMAP bmp;
    long bytes;
    unsigned long stamp;
} CACHED;

static CACHED g_cache[CACHE_ENTRIES];
static unsigned long g_stamp;

/* Layout --------------------------------------------------------------- */

static void
set_rect(RECT *r, int l, int t, int rr, int b)
{
    r->left = l;
    r->top = t;
    r->right = rr;
    r->bottom = b;
}

static void
layout(const SLIDE *s, BOXES *b)
{
    int pic = s->picture >= 0, text = slide_text(s)[0] != 0;

    memset(b, 0, sizeof(*b));
    b->text_sizes = content_sizes;
    b->show_text = 1;
    switch (s->layout)
    {
    case LAYOUT_TITLE:
        b->title_valign = 2;
        b->title_align = DT_CENTER;
        b->text_align = DT_CENTER;
        b->title_size = 44;
        b->text_sizes = subtitle_sizes;
        if (pic)
        {
            set_rect(&b->picture, 160, 28, 480, 196);
            set_rect(&b->title, 48, 204, 592, 300);
            set_rect(&b->text, 64, 312, 576, 452);
        }
        else
        {
            set_rect(&b->title, 48, 90, 592, 250);
            set_rect(&b->text, 64, 266, 576, 440);
        }
        break;
    case LAYOUT_PICTURE:
        b->title_valign = 1;
        b->title_align = DT_CENTER;
        b->title_size = 24;
        b->grow = 1;
        b->show_text = 0;
        if (slide_title(s)[0])
        {
            set_rect(&b->picture, 16, 16, 624, 410);
            set_rect(&b->title, 16, 416, 624, 472);
        }
        else
        {
            set_rect(&b->picture, 0, 0, SLIDE_W, SLIDE_H);
            set_rect(&b->title, 16, 416, 624, 472);
        }
        break;
    default:
        b->title_valign = 1;
        b->title_align = DT_LEFT;
        b->text_align = DT_LEFT;
        b->title_size = 34;
        b->text_bullets = s->bullets;
        set_rect(&b->title, 32, 18, 608, 94);
        if (pic && text)
        {
            set_rect(&b->text, 40, 116, 336, 460);
            set_rect(&b->picture, 352, 116, 608, 460);
        }
        else
        {
            set_rect(&b->text, 40, 116, 600, 460);
            set_rect(&b->picture, 40, 116, 600, 460);
        }
        break;
    }
}

BOOL
render_on_title(const SLIDE *s, int x, int y)
{
    BOXES b;
    POINT pt;
    layout(s, &b);
    pt.x = x;
    pt.y = y;
    return PtInRect(&b.title, pt);
}

void
render_fit(const RECT *area, RECT *rc)
{
    int w = area->right - area->left, h = area->bottom - area->top;
    if (w * SLIDE_H > h * SLIDE_W)
        w = h * SLIDE_W / SLIDE_H;
    else
        h = w * SLIDE_H / SLIDE_W;
    rc->left = area->left + (area->right - area->left - w) / 2;
    rc->top = area->top + (area->bottom - area->top - h) / 2;
    rc->right = rc->left + w;
    rc->bottom = rc->top + h;
}

/* A box of the slide in pixels of rc */
static void
to_pixels(const RECT *rc, const RECT *units, RECT *px)
{
    int w = rc->right - rc->left, h = rc->bottom - rc->top;
    px->left = rc->left + units->left * w / SLIDE_W;
    px->top = rc->top + units->top * h / SLIDE_H;
    px->right = rc->left + units->right * w / SLIDE_W;
    px->bottom = rc->top + units->bottom * h / SLIDE_H;
}

static COLORREF
blend(COLORREF a, COLORREF b, int pct)
{
    return RGB((GetRValue(a) * pct + GetRValue(b) * (100 - pct)) / 100,
               (GetGValue(a) * pct + GetGValue(b) * (100 - pct)) / 100,
               (GetBValue(a) * pct + GetBValue(b) * (100 - pct)) / 100);
}

/* Text ----------------------------------------------------------------- */

static HFONT
make_font(int px, int bold)
{
    if (px < 1)
        px = 1;
    return CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, FONT_FACE);
}

typedef struct BLOCK
{
    const wchar_t *text;
    const int *sizes;           /* by level; one size for a title */
    int bold, bullets, levels;
    UINT align;
    double scale;
} BLOCK;

/* The height of the paragraphs at pct percent of their size, drawn from
   top when draw */
static int
block_run(HDC hdc, const BLOCK *b, const RECT *box, int pct, int draw, int top)
{
    HFONT fonts[MAX_LEVEL + 1] = { 0 }, old = NULL;
    const wchar_t *p = b->text;
    int y = top, first = 1, i;

    for (;;)
    {
        const wchar_t *nl = wcschr(p, '\n');
        int n = nl ? (int)(nl - p) : (int)wcslen(p), level = 0, px, h, x, gap;
        HFONT f;
        RECT r;

        if (b->levels)
        {
            while (n && *p == '\t')
            {
                p++;
                n--;
                if (level < MAX_LEVEL)
                    level++;
            }
        }
        px = (int)(b->sizes[level] * b->scale * pct / 100 + 0.5);
        if (!fonts[level])
            fonts[level] = make_font(px, b->bold);
        f = fonts[level];
        if (f)
        {
            HFONT prev = SelectObject(hdc, f);
            if (!old)
                old = prev;
        }
        gap = first ? 0 : (int)(px * 0.3);
        y += gap;
        x = box->left + (int)(level * LEVEL_INDENT * b->scale);
        if (b->bullets && n)
            x += (int)(px * 0.9);
        if (x > box->right - px)
            x = box->right - px;
        if (!n)
        {
            TEXTMETRICW tm;
            GetTextMetricsW(hdc, &tm);
            h = tm.tmHeight;
        }
        else
        {
            SetRect(&r, x, 0, box->right, 0);
            DrawTextW(hdc, p, n, &r, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX |
                      b->align);
            h = r.bottom - r.top;
            if (draw)
            {
                SetRect(&r, x, y, box->right, y + h);
                DrawTextW(hdc, p, n, &r, DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX | b->align);
                if (b->bullets)
                {
                    const wchar_t *bullet = (level & 1) ? L"\x2013" : L"\x2022";
                    TextOutW(hdc, box->left + (int)(level * LEVEL_INDENT * b->scale), y, bullet, 1);
                }
            }
        }
        y += h;
        first = 0;
        if (!nl)
            break;
        p = nl + 1;
    }
    if (old)
        SelectObject(hdc, old);
    for (i = 0; i <= MAX_LEVEL; i++)
    {
        if (fonts[i])
            DeleteObject(fonts[i]);
    }
    return y - top;
}

/* The paragraphs made to fit their box, then drawn */
static void
block_draw(HDC hdc, const BLOCK *b, const RECT *box, int valign)
{
    int pct, h = 0, top;

    for (pct = 100; pct >= 50; pct -= 10)
    {
        h = block_run(hdc, b, box, pct, 0, 0);
        if (h <= box->bottom - box->top)
            break;
    }
    if (pct < 50)
        pct = 50;
    top = box->top;
    if (valign == 1)
        top += (box->bottom - box->top - h) / 2;
    else if (valign == 2)
        top = box->bottom - h;
    if (top < box->top)
        top = box->top;
    block_run(hdc, b, box, pct, 1, top);
}

/* Pictures ------------------------------------------------------------- */

static void
cache_drop(CACHED *c)
{
    if (c->bmp)
        DeleteObject(c->bmp);
    memset(c, 0, sizeof(*c));
}

void
render_forget(void)
{
    int i;
    for (i = 0; i < CACHE_ENTRIES; i++)
        cache_drop(&g_cache[i]);
}

/* The picture as a DIB of w by h, NULL when it cannot be read */
static HBITMAP
cache_get(DOC *d, int picture, int w, int h, unsigned long bg)
{
    CACHED *c, *slot = NULL;
    long stride = ((long)w * 3 + 3) & ~3L, bytes = stride * h, total = 0;
    BITMAPINFO bi;
    void *bits = NULL;
    unsigned char *data;
    size_t len;
    int i;

    for (i = 0; i < CACHE_ENTRIES; i++)
    {
        c = &g_cache[i];
        if (c->used && c->picture == picture && c->w == w && c->h == h && c->bg == bg)
        {
            c->stamp = ++g_stamp;
            return c->bmp;
        }
    }

    /* room: the least recently drawn go */
    for (;;)
    {
        CACHED *oldest = NULL;
        total = 0;
        slot = NULL;
        for (i = 0; i < CACHE_ENTRIES; i++)
        {
            c = &g_cache[i];
            if (!c->used)
            {
                if (!slot)
                    slot = c;
                continue;
            }
            total += c->bytes;
            if (!oldest || c->stamp < oldest->stamp)
                oldest = c;
        }
        if (slot && (total + bytes <= CACHE_BUDGET || !oldest))
            break;
        if (!oldest)
            break;
        cache_drop(oldest);
    }
    if (!slot)
        return NULL;

    slot->used = 1;
    slot->picture = picture;
    slot->w = w;
    slot->h = h;
    slot->bg = bg;
    slot->stamp = ++g_stamp;

    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;
    if (doc_picture_data(d, picture, &data, &len) == DOC_OK)
    {
        HCURSOR cursor = SetCursor(LoadCursor(NULL, IDC_WAIT));
        slot->bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (slot->bmp && bits)
        {
            PICSRC src;
            PICOUT out;
            picsrc_memory(&src, data, len);
            memset(&out, 0, sizeof(out));
            out.width = w;
            out.height = h;
            out.format = PICOUT_BGR;
            out.background = bg;
            out.bits = bits;
            out.stride = stride;
            if (pic_decode(&src, &out))
            {
                DeleteObject(slot->bmp);
                slot->bmp = NULL;
            }
            else
            {
                GdiFlush();
                slot->bytes = bytes;
            }
        }
        free(data);
        SetCursor(cursor);
    }
    slot->failed = slot->bmp == NULL;
    return slot->bmp;
}

static void
draw_picture(HDC hdc, DOC *d, const SLIDE *s, const RECT *box, int grow, double scale)
{
    const PICTURE *p;
    int bw = box->right - box->left, bh = box->bottom - box->top, w, h, x, y;
    HBITMAP bmp;

    if (s->picture < 0 || s->picture >= d->npictures || bw <= 0 || bh <= 0)
        return;
    p = &d->pictures[s->picture];
    pic_fit((int)(p->width * scale + 0.5), (int)(p->height * scale + 0.5), bw, bh, grow, &w, &h);
    if (w <= 0 || h <= 0)
        return;
    x = box->left + (bw - w) / 2;
    y = box->top + (bh - h) / 2;
    bmp = cache_get(d, s->picture, w, h, s->background);
    if (bmp)
    {
        HDC mem = CreateCompatibleDC(hdc);
        if (mem)
        {
            HGDIOBJ old = SelectObject(mem, bmp);
            BitBlt(hdc, x, y, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteDC(mem);
        }
    }
    else
    {
        /* a picture that cannot be read: a crossed box */
        HPEN pen = CreatePen(PS_SOLID, 1, blend(slide_text_color(s), s->background, 50));
        HGDIOBJ old = SelectObject(hdc, pen);
        HGDIOBJ oldb = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, x, y, x + w, y + h);
        MoveToEx(hdc, x, y, NULL);
        LineTo(hdc, x + w, y + h);
        MoveToEx(hdc, x + w - 1, y, NULL);
        LineTo(hdc, x - 1, y + h);
        SelectObject(hdc, oldb);
        SelectObject(hdc, old);
        DeleteObject(pen);
    }
}

/* Slides --------------------------------------------------------------- */

static void
hint(HDC hdc, const RECT *box, const wchar_t *text, COLORREF color, double scale)
{
    HPEN pen = CreatePen(PS_DOT, 1, color);
    HGDIOBJ old = SelectObject(hdc, pen), oldb = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    HFONT font = make_font((int)(18 * scale + 0.5), FALSE);
    HGDIOBJ oldf = font ? SelectObject(hdc, font) : NULL;
    RECT r = *box;

    Rectangle(hdc, box->left, box->top, box->right, box->bottom);
    SetTextColor(hdc, color);
    DrawTextW(hdc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (oldf)
        SelectObject(hdc, oldf);
    if (font)
        DeleteObject(font);
    SelectObject(hdc, oldb);
    SelectObject(hdc, old);
    DeleteObject(pen);
}

void
render_slide(HDC hdc, DOC *d, const SLIDE *s, const RECT *rc, BOOL hints)
{
    BOXES b;
    RECT box;
    COLORREF bg = (COLORREF)s->background, fg = (COLORREF)slide_text_color(s);
    HBRUSH brush = CreateSolidBrush(bg);
    double scale = (double)(rc->right - rc->left) / SLIDE_W;
    int saved = SaveDC(hdc);
    BLOCK blk;

    IntersectClipRect(hdc, rc->left, rc->top, rc->right, rc->bottom);
    FillRect(hdc, rc, brush);
    DeleteObject(brush);
    SetBkMode(hdc, TRANSPARENT);
    layout(s, &b);

    if (s->picture >= 0)
    {
        to_pixels(rc, &b.picture, &box);
        draw_picture(hdc, d, s, &box, b.grow, scale);
    }

    memset(&blk, 0, sizeof(blk));
    blk.scale = scale;
    SetTextColor(hdc, fg);
    to_pixels(rc, &b.title, &box);
    if (slide_title(s)[0])
    {
        int size = b.title_size;
        blk.text = slide_title(s);
        blk.sizes = &size;
        blk.bold = 1;
        blk.align = b.title_align;
        block_draw(hdc, &blk, &box, b.title_valign);
        SetTextColor(hdc, fg);
    }
    else if (hints)
    {
        hint(hdc, &box, L"Title", blend(fg, bg, 40), scale);
        SetTextColor(hdc, fg);
    }
    if (s->layout == LAYOUT_CONTENT && slide_title(s)[0])
    {
        /* a rule under the title */
        int y = rc->top + 100 * (rc->bottom - rc->top) / SLIDE_H;
        int t = scale >= 1.5 ? 2 : 1;
        RECT line;
        HBRUSH rule = CreateSolidBrush(blend(fg, bg, 45));
        to_pixels(rc, &b.title, &box);
        SetRect(&line, box.left, y, box.right, y + t);
        FillRect(hdc, &line, rule);
        DeleteObject(rule);
    }

    if (b.show_text)
    {
        to_pixels(rc, &b.text, &box);
        if (slide_text(s)[0])
        {
            blk.text = slide_text(s);
            blk.sizes = b.text_sizes;
            blk.bold = 0;
            blk.levels = 1;
            blk.bullets = b.text_bullets;
            blk.align = b.text_align;
            block_draw(hdc, &blk, &box, 0);
        }
        else if (hints && s->picture < 0)
        {
            hint(hdc, &box, s->layout == LAYOUT_TITLE ? L"Subtitle" : L"Text", blend(fg, bg, 40),
                 scale);
        }
    }
    else if (hints && s->picture < 0)
    {
        to_pixels(rc, &b.picture, &box);
        InflateRect(&box, -(int)(40 * scale), -(int)(40 * scale));
        hint(hdc, &box, L"Picture (Slide menu, Insert Picture)", blend(fg, bg, 40), scale);
    }
    RestoreDC(hdc, saved);
}

void
render_sketch(HDC hdc, const SLIDE *s, const RECT *rc)
{
    COLORREF bg = (COLORREF)s->background, fg = (COLORREF)slide_text_color(s);
    HBRUSH brush = CreateSolidBrush(bg), ink = CreateSolidBrush(blend(fg, bg, 80));
    HBRUSH light = CreateSolidBrush(blend(fg, bg, 35));
    int w = rc->right - rc->left, h = rc->bottom - rc->top;
    int title = slide_title(s)[0] != 0, text = slide_text(s)[0] != 0, pic = s->picture >= 0;
    RECT r;
    int i;

#define AT(l, t, rr, b) SetRect(&r, rc->left + (l) * w / 100, rc->top + (t) * h / 100, \
                                rc->left + (rr) * w / 100, rc->top + (b) * h / 100)
    FillRect(hdc, rc, brush);
    switch (s->layout)
    {
    case LAYOUT_TITLE:
        if (pic)
        {
            AT(30, 8, 70, 38);
            FillRect(hdc, &r, light);
        }
        if (title)
        {
            AT(20, pic ? 46 : 38, 80, pic ? 54 : 48);
            FillRect(hdc, &r, ink);
        }
        if (text)
        {
            AT(30, pic ? 66 : 60, 70, pic ? 70 : 64);
            FillRect(hdc, &r, light);
        }
        break;
    case LAYOUT_PICTURE:
        if (pic)
        {
            AT(6, 6, 94, title ? 80 : 94);
            FillRect(hdc, &r, light);
        }
        if (title)
        {
            AT(30, 86, 70, 92);
            FillRect(hdc, &r, ink);
        }
        break;
    default:
        if (title)
        {
            AT(8, 8, 60, 16);
            FillRect(hdc, &r, ink);
        }
        if (text)
        {
            for (i = 0; i < 4; i++)
            {
                AT(10, 30 + i * 14, pic ? 46 : 80 - i * 8, 33 + i * 14);
                if (r.bottom <= r.top)
                    r.bottom = r.top + 1;
                FillRect(hdc, &r, light);
            }
        }
        if (pic)
        {
            AT(text ? 56 : 20, 28, 92, 88);
            FillRect(hdc, &r, light);
        }
        break;
    }
#undef AT
    DeleteObject(brush);
    DeleteObject(ink);
    DeleteObject(light);
}
