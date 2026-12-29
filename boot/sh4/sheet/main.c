/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Spreadsheet: the program (ROADMAP-SH4.md stage 8)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The window: the cell name and the formula bar at the top, the grid, the
 * status bar (the sum, average and count of the selected numbers). The
 * grid is drawn row by row into a bitmap of one row (no flicker, without
 * a bitmap of the whole grid in the 16 MB). A cell is edited in place by
 * an edit control over it: typing starts it, F2 or a double click edits
 * what is there; Enter, Tab and the up and down arrows end it, Escape
 * cancels it.
 *
 * Each change can be undone (UNDO_DEPTH of them): an undo record holds
 * the cells of the area it changed as they were, or the whole sheet for
 * the insertion and deletion of rows and columns. Copy puts the shown
 * values on the clipboard as tab separated text (for Notepad, WordPad and
 * other spreadsheets) and keeps the cells: when the clipboard still has
 * that text, Paste puts the cells back with their formulas moved as
 * copied; any other text is pasted as typed, one cell per field.
 */

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>
#include "sheet.h"
#include "resource.h"

#define APP_NAME        L"Spreadsheet"
#define MAIN_CLASS      L"DcSheetMain"
#define GRID_CLASS      L"DcSheetGrid"
#define DEFAULT_COLW    SHEET_DEFAULT_WIDTH
#define MIN_COLW        12
#define MAX_COLW        640
#define UNDO_DEPTH      50
#define BIG_AREA        4096    /* cells: a larger selection is cut to the used ones */
#define REFBOX_WIDTH    64
#define STATS_WIDTH     260

#define COLOR_HEADER    RGB(232, 232, 232)
#define COLOR_HEADSEL   RGB(196, 208, 232)
#define COLOR_HEADLINE  RGB(160, 160, 160)
#define COLOR_GRIDLINE  RGB(212, 212, 212)
#define COLOR_SELECTED  RGB(214, 226, 250)
#define COLOR_OUTSIDE   RGB(160, 160, 160)
#define COLOR_ERRORTEXT RGB(176, 0, 0)

typedef struct UNDOITEM
{
    int r, c;
    CELLSNAP snap;
} UNDOITEM;

typedef struct UNDO
{
    int all;                    /* the whole sheet and the column widths */
    int r1, c1, r2, c2;         /* else this area */
    int count;
    UNDOITEM *items;
    int widths[SHEET_COLS];
    int actr, actc, endr, endc;
} UNDO;

static HINSTANCE g_inst;
static HWND g_main, g_grid, g_ref, g_bar, g_status, g_edit;
static HFONT g_fonts[4];        /* plain, bold, italic, bold italic */
static HBRUSH g_brheader, g_brheadsel, g_brselected, g_broutside;
static HPEN g_penheadline, g_pengrid;
static HACCEL g_accel;
static HBITMAP g_band;
static int g_bandw, g_bandh;
static int g_rowh, g_headh, g_rowheadw;

static SHEET g_sheet, g_loaded;
static int g_top, g_left;               /* the first row and column shown */
static int g_actr, g_actc;              /* the active cell */
static int g_endr, g_endc;              /* the other corner of the selection */
static BOOL g_editing;
static WNDPROC g_editproc;
static int g_dragcol = -1, g_dragx0, g_dragw0;
static BOOL g_selecting;

static WCHAR g_path[MAX_PATH];
static BOOL g_modified;

static UNDO *g_undo[UNDO_DEPTH], *g_redo[UNDO_DEPTH];
static int g_nundo, g_nredo;

static struct
{
    int rows, cols, r0, c0;
    CELLSNAP *snaps;
    WCHAR *text;
} g_clip;

static void edit_commit(int dr, int dc, BOOL focus);

/* Helpers ----------------------------------------------------------------- */

static int
clamp(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

static int
col_width(int c)
{
    return g_sheet.colwidth[c] ? g_sheet.colwidth[c] : DEFAULT_COLW;
}

static void
grid_size(int *w, int *h)
{
    RECT rc;
    GetClientRect(g_grid, &rc);
    *w = rc.right;
    *h = rc.bottom;
}

/* The rows shown whole */
static int
visible_rows(void)
{
    int w, h;
    grid_size(&w, &h);
    return max(1, (h - g_headh) / g_rowh);
}

static int
visible_cols(void)
{
    int w, h, x, c, n = 0;
    grid_size(&w, &h);
    for (x = g_rowheadw, c = g_left; c < SHEET_COLS; c++)
    {
        x += col_width(c);
        if (x > w)
            break;
        n++;
    }
    return max(1, n);
}

/* The left edge of column c, -1 if before the first one shown */
static int
col_left(int c)
{
    int x = g_rowheadw, i;
    if (c < g_left)
        return -1;
    for (i = g_left; i < c; i++)
        x += col_width(i);
    return x;
}

static void
cell_rect(int r, int c, RECT *rc)
{
    rc->left = col_left(c);
    rc->right = rc->left + col_width(c);
    rc->top = g_headh + (r - g_top) * g_rowh;
    rc->bottom = rc->top + g_rowh;
}

/* The cell at a point of the grid, clamped to the sheet */
static void
hit_cell(int x, int y, int *r, int *c)
{
    int i, left = g_rowheadw;
    if (y < g_headh)
        *r = g_top > 0 ? g_top - 1 : 0;
    else
        *r = clamp(g_top + (y - g_headh) / g_rowh, 0, SHEET_ROWS - 1);
    if (x < g_rowheadw)
    {
        *c = g_left > 0 ? g_left - 1 : 0;
        return;
    }
    for (i = g_left; i < SHEET_COLS; i++)
    {
        left += col_width(i);
        if (x < left)
        {
            *c = i;
            return;
        }
    }
    *c = SHEET_COLS - 1;
}

/* The column whose right border is at x in the header, or -1 */
static int
hit_col_border(int x)
{
    int c, right = g_rowheadw, w, h;
    grid_size(&w, &h);
    for (c = g_left; c < SHEET_COLS && right < w + 4; c++)
    {
        right += col_width(c);
        if (x >= right - 3 && x <= right + 3)
            return c;
    }
    return -1;
}

static void
sel_rect(int *r1, int *c1, int *r2, int *c2)
{
    *r1 = min(g_actr, g_endr);
    *r2 = max(g_actr, g_endr);
    *c1 = min(g_actc, g_endc);
    *c2 = max(g_actc, g_endc);
}

/* The selection; a large one cut to the used part of the sheet (with the
   active cell) */
static void
sel_area(int *r1, int *c1, int *r2, int *c2)
{
    int rows, cols;
    sel_rect(r1, c1, r2, c2);
    if ((*r2 - *r1 + 1) * (*c2 - *c1 + 1) <= BIG_AREA)
        return;
    sheet_extent(&g_sheet, &rows, &cols);
    *r2 = min(*r2, max(rows - 1, g_actr));
    *c2 = min(*c2, max(cols - 1, g_actc));
    if (*r2 < *r1)
        *r2 = *r1;
    if (*c2 < *c1)
        *c2 = *c1;
}

static void
cell_name(int r, int c, WCHAR *buf)
{
    WCHAR col[4];
    sheet_col_name(c, col);
    _snwprintf(buf, 16, L"%s%d", col, r + 1);
    buf[15] = 0;
}

static HFONT
cell_font(const CELL *cell)
{
    int i = 0;
    if (cell)
        i = (cell->format.bold ? 1 : 0) + (cell->format.italic ? 2 : 0);
    return g_fonts[i];
}

static FORMAT
default_format(void)
{
    FORMAT f;
    memset(&f, 0, sizeof(f));
    f.decimals = DECIMALS_GENERAL;
    return f;
}

static void
invalidate(void)
{
    InvalidateRect(g_grid, NULL, FALSE);
}

static void
status_message(const WCHAR *text)
{
    SendMessageW(g_status, SB_SETTEXTW, 0, (LPARAM)text);
}

/* The window title, the cell name and the bars ---------------------------- */

static const WCHAR *
file_name(void)
{
    const WCHAR *name = g_path, *p;
    if (!g_path[0])
        return L"Untitled";
    for (p = g_path; *p; p++)
    {
        if (*p == '\\' || *p == '/' || *p == ':')
            name = p + 1;
    }
    return name;
}

static void
update_title(void)
{
    WCHAR title[MAX_PATH + 32];
    _snwprintf(title, MAX_PATH + 32, L"%s%s - %s", g_modified ? L"*" : L"", file_name(), APP_NAME);
    title[MAX_PATH + 31] = 0;
    SetWindowTextW(g_main, title);
}

static void
set_modified(void)
{
    if (!g_modified)
    {
        g_modified = TRUE;
        update_title();
    }
}

static void
update_stats(void)
{
    WCHAR text[160], sum[64], avg[64];
    int r1, c1, r2, c2, r, c, count = 0;
    double total = 0;
    VALUE v;

    sel_area(&r1, &c1, &r2, &c2);
    text[0] = 0;
    if (r1 != r2 || c1 != c2)
    {
        for (r = r1; r <= r2; r++)
        {
            if (!g_sheet.rows[r])
                continue;
            for (c = c1; c <= c2; c++)
            {
                CELL *cell = g_sheet.rows[r][c];
                if (cell && cell->value.type == V_NUM)
                {
                    total += cell->value.num;
                    count++;
                }
            }
        }
        if (count)
        {
            memset(&v, 0, sizeof(v));
            v.type = V_NUM;
            v.num = total;
            sheet_value_text(&v, NULL, 10, sum, 64);
            v.num = total / count;
            sheet_value_text(&v, NULL, 10, avg, 64);
            _snwprintf(text, 160, L"Sum: %s   Average: %s   Count: %d", sum, avg, count);
            text[159] = 0;
        }
    }
    SendMessageW(g_status, SB_SETTEXTW, 1, (LPARAM)text);
}

static void
update_bar(void)
{
    WCHAR name[16];
    CELL *cell = sheet_get(&g_sheet, g_actr, g_actc);
    cell_name(g_actr, g_actc, name);
    SetWindowTextW(g_ref, name);
    if (!g_editing)
        SetWindowTextW(g_bar, cell && cell->input ? cell->input : L"");
    update_stats();
}

/* Scrolling --------------------------------------------------------------- */

static void
update_scrollbars(void)
{
    SCROLLINFO si;
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = SHEET_ROWS - 1;
    si.nPage = visible_rows();
    si.nPos = g_top;
    SetScrollInfo(g_grid, SB_VERT, &si, TRUE);
    si.nMax = SHEET_COLS - 1;
    si.nPage = visible_cols();
    si.nPos = g_left;
    SetScrollInfo(g_grid, SB_HORZ, &si, TRUE);
}

static void
scroll_to(int top, int left)
{
    top = clamp(top, 0, SHEET_ROWS - visible_rows());
    left = clamp(left, 0, SHEET_COLS - 1);
    if (top == g_top && left == g_left)
        return;
    edit_commit(0, 0, TRUE);
    g_top = top;
    g_left = left;
    update_scrollbars();
    invalidate();
}

static void
ensure_visible(int r, int c)
{
    int top = g_top, left = g_left, rows = visible_rows(), w, h, x, i;

    if (r < top)
        top = r;
    else if (r >= top + rows)
        top = r - rows + 1;
    if (c < left)
    {
        left = c;
    }
    else
    {
        grid_size(&w, &h);
        for (;;)
        {
            for (x = g_rowheadw, i = left; i <= c; i++)
                x += col_width(i);
            if (x <= w || left >= c)
                break;
            left++;
        }
    }
    scroll_to(top, left);
}

static void
move_to(int r, int c, BOOL extend)
{
    r = clamp(r, 0, SHEET_ROWS - 1);
    c = clamp(c, 0, SHEET_COLS - 1);
    g_endr = r;
    g_endc = c;
    if (!extend)
    {
        g_actr = r;
        g_actc = c;
    }
    ensure_visible(r, c);
    invalidate();
    update_bar();
}

/* Painting ---------------------------------------------------------------- */

static void
draw_text(HDC hdc, const WCHAR *text, RECT *rc, UINT align)
{
    DrawTextW(hdc, text, -1, rc, align | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}

static void
hline(HDC hdc, int x1, int x2, int y)
{
    MoveToEx(hdc, x1, y, NULL);
    LineTo(hdc, x2, y);
}

static void
vline(HDC hdc, int x, int y1, int y2)
{
    MoveToEx(hdc, x, y1, NULL);
    LineTo(hdc, x, y2);
}

static void
paint_header(HDC hdc, int w, int c1, int c2)
{
    RECT rc;
    WCHAR name[4];
    int x = g_rowheadw, c;

    SetRect(&rc, 0, 0, w, g_headh);
    FillRect(hdc, &rc, g_brheader);
    SelectObject(hdc, g_penheadline);
    SelectObject(hdc, g_fonts[0]);
    for (c = g_left; c < SHEET_COLS && x < w; c++)
    {
        int cw = col_width(c);
        SetRect(&rc, x, 0, x + cw, g_headh);
        if (c >= c1 && c <= c2)
            FillRect(hdc, &rc, g_brheadsel);
        sheet_col_name(c, name);
        draw_text(hdc, name, &rc, DT_CENTER);
        vline(hdc, x + cw - 1, 0, g_headh);
        x += cw;
    }
    if (x < w)
    {
        SetRect(&rc, x, 0, w, g_headh);
        FillRect(hdc, &rc, g_broutside);
    }
    vline(hdc, g_rowheadw - 1, 0, g_headh);
    hline(hdc, 0, w, g_headh - 1);
}

/* The text of a cell as it fits in width pixels */
static void
fit_text(HDC hdc, const CELL *cell, int width, WCHAR *text, int size)
{
    SIZE sz;
    int precision;

    sheet_value_text(&cell->value, &cell->format, 0, text, size);
    if (cell->value.type != V_NUM)
        return;
    GetTextExtentPoint32W(hdc, text, (int)wcslen(text), &sz);
    if (sz.cx <= width)
        return;
    /* the general format: fewer digits; else, or still too wide, #### */
    if (cell->format.decimals < 0)
    {
        for (precision = 9; precision >= 2; precision--)
        {
            sheet_value_text(&cell->value, &cell->format, precision, text, size);
            GetTextExtentPoint32W(hdc, text, (int)wcslen(text), &sz);
            if (sz.cx <= width)
                return;
        }
    }
    GetTextExtentPoint32W(hdc, L"#", 1, &sz);
    {
        int n = sz.cx > 0 ? width / sz.cx : 1, i;
        n = clamp(n, 1, size - 1);
        for (i = 0; i < n; i++)
            text[i] = '#';
        text[n] = 0;
    }
}

static void
paint_row(HDC hdc, int w, int r, int r1, int c1, int r2, int c2)
{
    WCHAR text[SHEET_MAX_INPUT + 64];
    RECT rc;
    int x, c;

    SetRect(&rc, 0, 0, w, g_rowh);
    FillRect(hdc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));

    /* the row header */
    SetRect(&rc, 0, 0, g_rowheadw, g_rowh);
    FillRect(hdc, &rc, (r >= r1 && r <= r2 && r < SHEET_ROWS) ? g_brheadsel : g_brheader);
    SelectObject(hdc, g_penheadline);
    vline(hdc, g_rowheadw - 1, 0, g_rowh);
    hline(hdc, 0, g_rowheadw, g_rowh - 1);
    if (r >= SHEET_ROWS)
    {
        SetRect(&rc, 0, 0, w, g_rowh);
        FillRect(hdc, &rc, g_broutside);
        return;
    }
    SelectObject(hdc, g_fonts[0]);
    SetTextColor(hdc, RGB(0, 0, 0));
    _snwprintf(text, 16, L"%d", r + 1);
    text[15] = 0;
    draw_text(hdc, text, &rc, DT_CENTER);

    /* backgrounds and grid lines */
    SelectObject(hdc, g_pengrid);
    for (x = g_rowheadw, c = g_left; c < SHEET_COLS && x < w; c++)
    {
        int cw = col_width(c);
        if (r >= r1 && r <= r2 && c >= c1 && c <= c2 && !(r == g_actr && c == g_actc))
        {
            SetRect(&rc, x, 0, x + cw, g_rowh);
            FillRect(hdc, &rc, g_brselected);
        }
        vline(hdc, x + cw - 1, 0, g_rowh);
        x += cw;
    }
    hline(hdc, g_rowheadw, x, g_rowh - 1);
    if (x < w)
    {
        SetRect(&rc, x, 0, w, g_rowh);
        FillRect(hdc, &rc, g_broutside);
    }

    /* the values; a text runs over the empty cells on its right */
    for (x = g_rowheadw, c = g_left; c < SHEET_COLS && x < w; x += col_width(c), c++)
    {
        CELL *cell = sheet_get(&g_sheet, r, c);
        int cw = col_width(c), align, right;
        UINT flags;

        if (!cell || cell->value.type == V_EMPTY)
            continue;
        SelectObject(hdc, cell_font(cell));
        SetTextColor(hdc, cell->value.type == V_ERR ? COLOR_ERRORTEXT : RGB(0, 0, 0));
        fit_text(hdc, cell, cw - 6, text, (int)(sizeof(text) / sizeof(text[0])));

        align = cell->format.align;
        if (align == ALIGN_GENERAL)
        {
            align = cell->value.type == V_NUM ? ALIGN_RIGHT :
                    cell->value.type == V_STR ? ALIGN_LEFT : ALIGN_CENTER;
        }
        flags = align == ALIGN_RIGHT ? DT_RIGHT : align == ALIGN_CENTER ? DT_CENTER : DT_LEFT;

        right = x + cw;
        if (cell->value.type == V_STR && align == ALIGN_LEFT)
        {
            SIZE sz;
            int next;
            GetTextExtentPoint32W(hdc, text, (int)wcslen(text), &sz);
            for (next = c + 1; next < SHEET_COLS && x + sz.cx + 6 > right && right < w; next++)
            {
                CELL *n = sheet_get(&g_sheet, r, next);
                if (n && n->input)
                    break;
                right += col_width(next);
            }
        }
        SetRect(&rc, x + 3, 0, right - 3, g_rowh - 1);
        draw_text(hdc, text, &rc, flags);
    }
}

static void
paint_grid(HDC hdc)
{
    HDC mem;
    HGDIOBJ oldbmp, oldpen, oldfont;
    RECT rc;
    int w, h, y, r, r1, c1, r2, c2, bandh = max(g_rowh, g_headh);

    grid_size(&w, &h);
    if (w <= 0 || h <= 0)
        return;
    if (!g_band || g_bandw < w || g_bandh < bandh)
    {
        if (g_band)
            DeleteObject(g_band);
        g_band = CreateCompatibleBitmap(hdc, w, bandh);
        g_bandw = w;
        g_bandh = bandh;
    }
    mem = CreateCompatibleDC(hdc);
    if (!g_band || !mem)
    {
        if (mem)
            DeleteDC(mem);
        return;
    }
    oldbmp = SelectObject(mem, g_band);
    oldpen = SelectObject(mem, g_pengrid);
    oldfont = SelectObject(mem, g_fonts[0]);
    SetBkMode(mem, TRANSPARENT);
    sel_rect(&r1, &c1, &r2, &c2);

    paint_header(mem, w, c1, c2);
    BitBlt(hdc, 0, 0, w, g_headh, mem, 0, 0, SRCCOPY);
    for (y = g_headh, r = g_top; y < h; y += g_rowh, r++)
    {
        paint_row(mem, w, r, r1, c1, r2, c2);
        BitBlt(hdc, 0, y, w, g_rowh, mem, 0, 0, SRCCOPY);
    }

    SelectObject(mem, oldfont);
    SelectObject(mem, oldpen);
    SelectObject(mem, oldbmp);
    DeleteDC(mem);

    /* the frame of the active cell */
    if (g_actr >= g_top && g_actc >= g_left)
    {
        cell_rect(g_actr, g_actc, &rc);
        if (rc.top < h && rc.left < w)
        {
            HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
            RECT edge;
            SetRect(&edge, rc.left - 1, rc.top - 1, rc.right, rc.top + 1);
            FillRect(hdc, &edge, black);
            SetRect(&edge, rc.left - 1, rc.bottom - 2, rc.right, rc.bottom);
            FillRect(hdc, &edge, black);
            SetRect(&edge, rc.left - 1, rc.top - 1, rc.left + 1, rc.bottom);
            FillRect(hdc, &edge, black);
            SetRect(&edge, rc.right - 2, rc.top - 1, rc.right, rc.bottom);
            FillRect(hdc, &edge, black);
        }
    }
}

/* Undo -------------------------------------------------------------------- */

static void
undo_free(UNDO *u)
{
    int i;
    if (!u)
        return;
    for (i = 0; i < u->count; i++)
        sheet_snap_free(&u->items[i].snap);
    free(u->items);
    free(u);
}

/* The cells of an area (or of the whole sheet) as they are now */
static UNDO *
undo_capture(int all, int r1, int c1, int r2, int c2)
{
    UNDO *u = calloc(1, sizeof(UNDO));
    int r, c, n = 0;

    if (!u)
        return NULL;
    if (all)
    {
        r1 = c1 = 0;
        r2 = SHEET_ROWS - 1;
        c2 = SHEET_COLS - 1;
        memcpy(u->widths, g_sheet.colwidth, sizeof(u->widths));
    }
    u->all = all;
    u->r1 = r1;
    u->c1 = c1;
    u->r2 = r2;
    u->c2 = c2;
    u->actr = g_actr;
    u->actc = g_actc;
    u->endr = g_endr;
    u->endc = g_endc;

    for (r = r1; r <= r2; r++)
    {
        if (!g_sheet.rows[r])
            continue;
        for (c = c1; c <= c2; c++)
        {
            if (g_sheet.rows[r][c])
                n++;
        }
    }
    u->items = n ? malloc(n * sizeof(UNDOITEM)) : NULL;
    if (n && !u->items)
    {
        free(u);
        return NULL;
    }
    for (r = r1; r <= r2 && u->count < n; r++)
    {
        if (!g_sheet.rows[r])
            continue;
        for (c = c1; c <= c2; c++)
        {
            if (!g_sheet.rows[r][c])
                continue;
            u->items[u->count].r = r;
            u->items[u->count].c = c;
            sheet_snap(&g_sheet, r, c, &u->items[u->count].snap);
            u->count++;
        }
    }
    return u;
}

/* The sheet as u has it */
static void
undo_apply(const UNDO *u)
{
    int r, c, i;

    if (u->all)
    {
        sheet_clear(&g_sheet);
        memcpy(g_sheet.colwidth, u->widths, sizeof(u->widths));
    }
    else
    {
        for (r = u->r1; r <= u->r2; r++)
        {
            if (!g_sheet.rows[r])
                continue;
            for (c = u->c1; c <= u->c2; c++)
                sheet_clear_cell(&g_sheet, r, c);
        }
    }
    for (i = 0; i < u->count; i++)
        sheet_unsnap(&g_sheet, u->items[i].r, u->items[i].c, &u->items[i].snap);
    g_actr = u->actr;
    g_actc = u->actc;
    g_endr = u->endr;
    g_endc = u->endc;
}

static void
stack_push(UNDO **stack, int *n, UNDO *u)
{
    if (*n == UNDO_DEPTH)
    {
        undo_free(stack[0]);
        memmove(stack, stack + 1, (UNDO_DEPTH - 1) * sizeof(UNDO *));
        (*n)--;
    }
    stack[(*n)++] = u;
}

static void
stack_clear(UNDO **stack, int *n)
{
    while (*n)
        undo_free(stack[--*n]);
}

/* Before a change of an area (or of the whole sheet) */
static void
undo_record(int all, int r1, int c1, int r2, int c2)
{
    UNDO *u = undo_capture(all, r1, c1, r2, c2);
    if (!u)
        return;
    stack_push(g_undo, &g_nundo, u);
    stack_clear(g_redo, &g_nredo);
}

static void
after_change(void)
{
    sheet_recalc(&g_sheet);
    set_modified();
    invalidate();
    update_bar();
}

static void
undo_step(UNDO **from, int *nfrom, UNDO **to, int *nto)
{
    UNDO *u, *inverse;
    if (!*nfrom)
        return;
    u = from[--*nfrom];
    inverse = undo_capture(u->all, u->r1, u->c1, u->r2, u->c2);
    undo_apply(u);
    undo_free(u);
    if (inverse)
        stack_push(to, nto, inverse);
    ensure_visible(g_actr, g_actc);
    after_change();
}

/* Editing ----------------------------------------------------------------- */

static void
edit_fit(void)
{
    WCHAR *text;
    RECT rc;
    HDC hdc;
    SIZE sz;
    int len, width, w, h;

    if (!g_editing)
        return;
    cell_rect(g_actr, g_actc, &rc);
    grid_size(&w, &h);
    len = GetWindowTextLengthW(g_edit);
    text = malloc((len + 1) * sizeof(WCHAR));
    width = rc.right - rc.left + 1;
    if (text)
    {
        GetWindowTextW(g_edit, text, len + 1);
        hdc = GetDC(g_edit);
        SelectObject(hdc, (HFONT)SendMessageW(g_edit, WM_GETFONT, 0, 0));
        GetTextExtentPoint32W(hdc, text, len, &sz);
        ReleaseDC(g_edit, hdc);
        width = max(width, sz.cx + 12);
        SetWindowTextW(g_bar, text);
        free(text);
    }
    width = min(width, w - rc.left);
    SetWindowPos(g_edit, HWND_TOP, rc.left - 1, rc.top - 1, width, rc.bottom - rc.top + 1,
                 SWP_NOACTIVATE);
}

static void
edit_begin(const WCHAR *initial, BOOL keep)
{
    CELL *cell;
    const WCHAR *text;
    int len;

    if (g_editing)
        return;
    ensure_visible(g_actr, g_actc);
    cell = sheet_get(&g_sheet, g_actr, g_actc);
    text = keep ? (cell && cell->input ? cell->input : L"") : initial;
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)cell_font(cell), FALSE);
    SetWindowTextW(g_edit, text);
    g_editing = TRUE;
    edit_fit();
    ShowWindow(g_edit, SW_SHOW);
    SetFocus(g_edit);
    len = (int)wcslen(text);
    SendMessageW(g_edit, EM_SETSEL, len, len);
    status_message(L"Enter: done   Esc: cancel");
}

/* The edited text into the cell; then dr, dc from it. focus: back to the
   grid (not when the focus is going elsewhere) */
static void
edit_commit(int dr, int dc, BOOL focus)
{
    WCHAR *text, message[96];
    CELL *cell;
    int len, errpos;

    if (!g_editing)
        return;
    len = GetWindowTextLengthW(g_edit);
    text = malloc((len + 1) * sizeof(WCHAR));
    g_editing = FALSE;
    ShowWindow(g_edit, SW_HIDE);
    if (focus)
        SetFocus(g_grid);
    status_message(L"");
    if (text)
    {
        GetWindowTextW(g_edit, text, len + 1);
        cell = sheet_get(&g_sheet, g_actr, g_actc);
        if (!((cell && cell->input && !wcscmp(cell->input, text)) ||
              ((!cell || !cell->input) && !text[0])))
        {
            undo_record(0, g_actr, g_actc, g_actr, g_actc);
            sheet_set_input(&g_sheet, g_actr, g_actc, text);
            after_change();
            errpos = sheet_formula_error(text);
            if (errpos)
            {
                _snwprintf(message, 96, L"The formula has an error at character %d", errpos + 1);
                message[95] = 0;
                status_message(message);
            }
        }
        free(text);
    }
    if (dr || dc)
        move_to(g_actr + dr, g_actc + dc, FALSE);
    else
    {
        invalidate();
        update_bar();
    }
}

static void
edit_cancel(void)
{
    if (!g_editing)
        return;
    g_editing = FALSE;
    ShowWindow(g_edit, SW_HIDE);
    SetFocus(g_grid);
    status_message(L"");
    invalidate();
    update_bar();
}

static LRESULT CALLBACK
EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    BOOL shift = GetKeyState(VK_SHIFT) < 0;
    LRESULT result;

    switch (msg)
    {
    case WM_KEYDOWN:
        switch (wp)
        {
        case VK_RETURN:
            edit_commit(shift ? -1 : 1, 0, TRUE);
            return 0;
        case VK_TAB:
            edit_commit(0, shift ? -1 : 1, TRUE);
            return 0;
        case VK_ESCAPE:
            edit_cancel();
            return 0;
        case VK_UP:
            edit_commit(-1, 0, TRUE);
            return 0;
        case VK_DOWN:
            edit_commit(1, 0, TRUE);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wp == '\r' || wp == '\t' || wp == 27)
            return 0;
        break;
    case WM_GETDLGCODE:
        return CallWindowProcW(g_editproc, hwnd, msg, wp, lp) | DLGC_WANTALLKEYS;
    case WM_KILLFOCUS:
        result = CallWindowProcW(g_editproc, hwnd, msg, wp, lp);
        edit_commit(0, 0, FALSE);
        return result;
    }
    return CallWindowProcW(g_editproc, hwnd, msg, wp, lp);
}

/* Changes of the selection ------------------------------------------------ */

static void
clear_selection(void)
{
    int r1, c1, r2, c2, r, c;
    sel_area(&r1, &c1, &r2, &c2);
    undo_record(0, r1, c1, r2, c2);
    for (r = r1; r <= r2; r++)
    {
        if (!g_sheet.rows[r])
            continue;
        for (c = c1; c <= c2; c++)
            sheet_clear_content(&g_sheet, r, c);
    }
    after_change();
}

static void
apply_format(UINT cmd)
{
    int r1, c1, r2, c2, r, c;
    CELL *act = sheet_get(&g_sheet, g_actr, g_actc);
    FORMAT base = act ? act->format : default_format(), f;

    sel_area(&r1, &c1, &r2, &c2);
    undo_record(0, r1, c1, r2, c2);
    for (r = r1; r <= r2; r++)
    {
        for (c = c1; c <= c2; c++)
        {
            CELL *cell = sheet_get(&g_sheet, r, c);
            f = cell ? cell->format : default_format();
            switch (cmd)
            {
            case IDM_BOLD: f.bold = !base.bold; break;
            case IDM_ITALIC: f.italic = !base.italic; break;
            case IDM_ALIGN_GENERAL: f.align = ALIGN_GENERAL; break;
            case IDM_ALIGN_LEFT: f.align = ALIGN_LEFT; break;
            case IDM_ALIGN_CENTER: f.align = ALIGN_CENTER; break;
            case IDM_ALIGN_RIGHT: f.align = ALIGN_RIGHT; break;
            case IDM_NUM_GENERAL: f.decimals = DECIMALS_GENERAL; f.percent = 0; break;
            case IDM_NUM_0: f.decimals = 0; f.percent = 0; break;
            case IDM_NUM_1: f.decimals = 1; f.percent = 0; break;
            case IDM_NUM_2: f.decimals = 2; f.percent = 0; break;
            case IDM_NUM_3: f.decimals = 3; f.percent = 0; break;
            case IDM_PCT_0: f.decimals = 0; f.percent = 1; break;
            case IDM_PCT_2: f.decimals = 2; f.percent = 1; break;
            case IDM_DEC_MORE:
                f.decimals = (signed char)(base.decimals < 0 ? 1 : min(base.decimals + 1, DECIMALS_MAX));
                break;
            case IDM_DEC_LESS:
                f.decimals = (signed char)(base.decimals <= 0 ? 0 : base.decimals - 1);
                break;
            }
            sheet_set_format(&g_sheet, r, c, &f);
        }
    }
    after_change();
}

static void
fill(BOOL down)
{
    int r1, c1, r2, c2, src, i, j, from, to;
    CELLSNAP snap;

    sel_area(&r1, &c1, &r2, &c2);
    /* from the first row (column) of the selection, or with one only, from
       the one before it */
    if (down)
    {
        src = r1 < r2 ? r1 : r1 - 1;
        from = src + 1;
        to = r2;
    }
    else
    {
        src = c1 < c2 ? c1 : c1 - 1;
        from = src + 1;
        to = c2;
    }
    if (src < 0 || from > to)
        return;
    if (down)
        undo_record(0, from, c1, to, c2);
    else
        undo_record(0, r1, from, r2, to);

    for (i = down ? c1 : r1; i <= (down ? c2 : r2); i++)
    {
        if (down)
            sheet_snap(&g_sheet, src, i, &snap);
        else
            sheet_snap(&g_sheet, i, src, &snap);
        for (j = from; j <= to; j++)
        {
            CELLSNAP copy = snap;
            WCHAR *moved = NULL;
            if (snap.input && snap.input[0] == '=')
            {
                moved = down ? sheet_shift_formula(snap.input, j - src, 0) :
                               sheet_shift_formula(snap.input, 0, j - src);
                copy.input = moved;
            }
            if (down)
                sheet_unsnap(&g_sheet, j, i, &copy);
            else
                sheet_unsnap(&g_sheet, i, j, &copy);
            free(moved);
        }
        sheet_snap_free(&snap);
    }
    after_change();
}

static void
insert_delete(BOOL isrow, BOOL insert)
{
    int r1, c1, r2, c2, at, count;

    sel_rect(&r1, &c1, &r2, &c2);
    at = isrow ? r1 : c1;
    count = isrow ? r2 - r1 + 1 : c2 - c1 + 1;
    if (count >= (isrow ? SHEET_ROWS : SHEET_COLS))
        return;
    undo_record(1, 0, 0, 0, 0);
    if (insert)
        sheet_insert(&g_sheet, isrow, at, count);
    else
        sheet_delete(&g_sheet, isrow, at, count);
    after_change();
}

/* Clipboard --------------------------------------------------------------- */

static void
clip_free(void)
{
    int i;
    for (i = 0; i < g_clip.rows * g_clip.cols; i++)
        sheet_snap_free(&g_clip.snaps[i]);
    free(g_clip.snaps);
    free(g_clip.text);
    memset(&g_clip, 0, sizeof(g_clip));
}

static BOOL
put_clipboard(const WCHAR *text)
{
    size_t bytes = (wcslen(text) + 1) * sizeof(WCHAR);
    HGLOBAL mem;
    BOOL ok = FALSE;

    if (!OpenClipboard(g_main))
        return FALSE;
    EmptyClipboard();
    mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem)
    {
        void *p = GlobalLock(mem);
        if (p)
        {
            memcpy(p, text, bytes);
            GlobalUnlock(mem);
            ok = SetClipboardData(CF_UNICODETEXT, mem) != NULL;
        }
        if (!ok)
            GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

static WCHAR *
get_clipboard(void)
{
    WCHAR *text = NULL;
    HANDLE mem;

    if (!OpenClipboard(g_main))
        return NULL;
    mem = GetClipboardData(CF_UNICODETEXT);
    if (mem)
    {
        const WCHAR *p = GlobalLock(mem);
        if (p)
        {
            text = sheet_strdup(p);
            GlobalUnlock(mem);
        }
    }
    CloseClipboard();
    return text;
}

static void
copy(BOOL cut)
{
    int r1, c1, r2, c2, rows, cols, r, c, i;
    size_t len = 0, size = 4096;
    WCHAR *text, value[SHEET_MAX_INPUT + 64], *grown;

    sel_area(&r1, &c1, &r2, &c2);
    sheet_extent(&g_sheet, &rows, &cols);
    if (r2 >= rows && rows > r1)
        r2 = rows - 1;
    if (c2 >= cols && cols > c1)
        c2 = cols - 1;

    clip_free();
    g_clip.rows = r2 - r1 + 1;
    g_clip.cols = c2 - c1 + 1;
    g_clip.r0 = r1;
    g_clip.c0 = c1;
    g_clip.snaps = calloc(g_clip.rows * g_clip.cols, sizeof(CELLSNAP));
    text = malloc(size * sizeof(WCHAR));
    if (!g_clip.snaps || !text)
    {
        free(text);
        clip_free();
        return;
    }

    for (r = r1, i = 0; r <= r2; r++)
    {
        for (c = c1; c <= c2; c++, i++)
        {
            CELL *cell = sheet_get(&g_sheet, r, c);
            size_t add;
            sheet_snap(&g_sheet, r, c, &g_clip.snaps[i]);
            value[0] = 0;
            if (cell)
                sheet_value_text(&cell->value, &cell->format, 15, value, SHEET_MAX_INPUT + 64);
            add = wcslen(value) + 2;
            if (len + add + 1 > size)
            {
                size = (len + add + 1) * 2;
                grown = realloc(text, size * sizeof(WCHAR));
                if (!grown)
                {
                    free(text);
                    clip_free();
                    return;
                }
                text = grown;
            }
            wcscpy(text + len, value);
            len += wcslen(value);
            if (c < c2)
                text[len++] = '\t';
        }
        text[len++] = '\r';
        text[len++] = '\n';
    }
    text[len] = 0;
    g_clip.text = text;
    put_clipboard(text);

    if (cut)
    {
        int er1, ec1, er2, ec2;
        sel_area(&er1, &ec1, &er2, &ec2);
        undo_record(0, er1, ec1, er2, ec2);
        for (r = er1; r <= er2; r++)
        {
            for (c = ec1; c <= ec2; c++)
                sheet_clear_cell(&g_sheet, r, c);
        }
        after_change();
    }
}

static void
paste(void)
{
    WCHAR *text = get_clipboard(), *p, *line, *field;
    int r, c, rows = 0, cols = 0, n, i;

    if (!text)
        return;

    if (g_clip.text && !wcscmp(text, g_clip.text))
    {
        /* the cells copied here, their formulas moved */
        rows = min(g_clip.rows, SHEET_ROWS - g_actr);
        cols = min(g_clip.cols, SHEET_COLS - g_actc);
        undo_record(0, g_actr, g_actc, g_actr + rows - 1, g_actc + cols - 1);
        for (r = 0; r < rows; r++)
        {
            for (c = 0; c < cols; c++)
            {
                CELLSNAP snap = g_clip.snaps[r * g_clip.cols + c];
                WCHAR *moved = NULL;
                if (snap.input && snap.input[0] == '=')
                {
                    moved = sheet_shift_formula(snap.input, g_actr - g_clip.r0, g_actc - g_clip.c0);
                    snap.input = moved;
                }
                sheet_unsnap(&g_sheet, g_actr + r, g_actc + c, &snap);
                free(moved);
            }
        }
    }
    else
    {
        /* text: lines of tab separated fields */
        size_t len = wcslen(text);
        while (len && (text[len - 1] == '\n' || text[len - 1] == '\r'))
            text[--len] = 0;
        for (p = text, n = 1, rows = 1; *p; p++)
        {
            if (*p == '\t')
                n++;
            else if (*p == '\n')
            {
                cols = max(cols, n);
                n = 1;
                rows++;
            }
        }
        cols = max(cols, n);
        rows = min(rows, SHEET_ROWS - g_actr);
        cols = min(cols, SHEET_COLS - g_actc);
        undo_record(0, g_actr, g_actc, g_actr + rows - 1, g_actc + cols - 1);
        for (p = text, r = 0; p && r < rows; r++)
        {
            WCHAR *next = wcschr(p, '\n');
            line = p;
            if (next)
            {
                *next = 0;
                if (next > line && next[-1] == '\r')
                    next[-1] = 0;
                p = next + 1;
            }
            else
            {
                p = NULL;
            }
            for (field = line, c = 0; field && c < cols; c++)
            {
                WCHAR *tab = wcschr(field, '\t');
                if (tab)
                    *tab = 0;
                if (wcslen(field) > SHEET_MAX_INPUT)
                    field[SHEET_MAX_INPUT] = 0;
                sheet_set_input(&g_sheet, g_actr + r, g_actc + c, field);
                field = tab ? tab + 1 : NULL;
            }
        }
    }
    free(text);

    /* the pasted area selected */
    i = 0;
    if (rows > 0 && cols > 0)
    {
        g_endr = g_actr + rows - 1;
        g_endc = g_actc + cols - 1;
        i = 1;
    }
    if (i)
        after_change();
}

/* Files ------------------------------------------------------------------- */

static BOOL
has_extension(const WCHAR *path, const WCHAR *ext)
{
    size_t len = wcslen(path), elen = wcslen(ext);
    return len >= elen && !_wcsicmp(path + len - elen, ext);
}

static BOOL
is_csv(const WCHAR *path)
{
    return has_extension(path, L".csv");
}

static BOOL
is_xlsx(const WCHAR *path)
{
    return has_extension(path, L".xlsx");
}

static void
error_box(const WCHAR *format, const WCHAR *path)
{
    WCHAR text[MAX_PATH + 128];
    _snwprintf(text, MAX_PATH + 128, format, path);
    text[MAX_PATH + 127] = 0;
    MessageBoxW(g_main, text, APP_NAME, MB_OK | MB_ICONERROR);
}

static void
reset_view(void)
{
    stack_clear(g_undo, &g_nundo);
    stack_clear(g_redo, &g_nredo);
    g_top = g_left = 0;
    g_actr = g_actc = g_endr = g_endc = 0;
    g_modified = FALSE;
    update_title();
    update_scrollbars();
    invalidate();
    update_bar();
}

static BOOL
load_file(const WCHAR *path)
{
    static const unsigned char ole[8] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };
    FILE *f = _wfopen(path, L"rb");
    unsigned char magic[8];
    size_t got;
    int result, truncated = 0, notes = 0, kept = 0;

    if (!f)
    {
        error_box(L"Cannot open %s.", path);
        return FALSE;
    }
    /* what the file is: by its first bytes, a ZIP archive being a workbook */
    got = fread(magic, 1, sizeof(magic), f);
    rewind(f);
    if (got == sizeof(magic) && !memcmp(magic, ole, sizeof(ole)))
    {
        fclose(f);
        error_box(L"%s is an Excel 97-2003 workbook (.xls), which this spreadsheet cannot read. "
                  L"Save it as an Excel workbook (.xlsx) or as CSV.", path);
        return FALSE;
    }
    sheet_init(&g_loaded);
    if (got >= 4 && !memcmp(magic, "PK\3\4", 4))
    {
        result = sheet_load_xlsx(&g_loaded, f, &notes, &kept);
        truncated = notes & XLSX_TRUNCATED;
    }
    else if (is_csv(path))
    {
        result = sheet_load_csv(&g_loaded, f, &truncated);
    }
    else
    {
        result = sheet_load_native(&g_loaded, f);
    }
    fclose(f);
    if (result)
    {
        sheet_clear(&g_loaded);
        error_box(result == -1 ? L"%s is not a spreadsheet file." :
                  result == -3 ? L"%s is too large to open." : L"Not enough memory to open %s.",
                  path);
        return FALSE;
    }

    /* the loaded cells become the sheet */
    sheet_clear(&g_sheet);
    g_sheet = g_loaded;
    sheet_init(&g_loaded);
    sheet_recalc(&g_sheet);

    lstrcpynW(g_path, path, MAX_PATH);
    reset_view();
    if (truncated || (notes & (XLSX_MORE_SHEETS | XLSX_VALUES_KEPT)))
    {
        WCHAR text[512] = L"";
        if (notes & XLSX_MORE_SHEETS)
            wcscat(text, L"Only the first sheet of the workbook was read.\n\n");
        if (truncated)
            wcscat(text, L"Only the first 1024 rows and 64 columns of the file were read.\n\n");
        if (notes & XLSX_VALUES_KEPT)
        {
            size_t len = wcslen(text);
            _snwprintf(text + len, 512 - len,
                       L"%d formulas use what this spreadsheet does not have (another sheet, "
                       L"a whole column or a function it lacks): their cells hold the values "
                       L"saved with them.\n\n", kept);
            text[511] = 0;
        }
        text[wcslen(text) - 2] = 0;
        MessageBoxW(g_main, text, APP_NAME, MB_OK | MB_ICONWARNING);
    }
    return TRUE;
}

static BOOL
save_file(const WCHAR *path)
{
    FILE *f = _wfopen(path, L"wb");
    int result;

    if (!f)
    {
        error_box(L"Cannot write %s.", path);
        return FALSE;
    }
    if (is_csv(path))
        result = sheet_save_csv(&g_sheet, f);
    else if (is_xlsx(path))
        result = sheet_save_xlsx(&g_sheet, f);
    else
        result = sheet_save_native(&g_sheet, f);
    if (fclose(f))
        result = -1;
    if (result)
    {
        error_box(L"Writing %s failed.", path);
        return FALSE;
    }
    lstrcpynW(g_path, path, MAX_PATH);
    g_modified = FALSE;
    update_title();
    return TRUE;
}

static BOOL
save(BOOL as)
{
    OPENFILENAMEW ofn;
    WCHAR path[MAX_PATH];
    size_t len;

    if (!as && g_path[0])
        return save_file(g_path);

    lstrcpynW(path, g_path, MAX_PATH);
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = L"Spreadsheet (*.sheet)\0*.sheet\0Excel workbook (*.xlsx)\0*.xlsx\0"
                      L"CSV, values only (*.csv)\0*.csv\0";
    ofn.nFilterIndex = !g_path[0] ? 1 : is_xlsx(g_path) ? 2 : is_csv(g_path) ? 3 : 1;
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetSaveFileNameW(&ofn))
        return FALSE;

    /* the extension of the type chosen, when the name has none */
    len = wcslen(path);
    if (!wcschr(path + ofn.nFileOffset, '.') && len + 7 < MAX_PATH)
        wcscat(path, ofn.nFilterIndex == 2 ? L".xlsx" : ofn.nFilterIndex == 3 ? L".csv" : L".sheet");

    if (is_csv(path) &&
        MessageBoxW(g_main, L"A CSV file keeps the values only: the formulas and the formats "
                    L"will not be in it.\n\nSave as CSV?", APP_NAME,
                    MB_YESNO | MB_ICONQUESTION) != IDYES)
    {
        return FALSE;
    }
    return save_file(path);
}

/* TRUE when the changes may be lost */
static BOOL
confirm_discard(void)
{
    WCHAR text[MAX_PATH + 64];
    if (!g_modified)
        return TRUE;
    _snwprintf(text, MAX_PATH + 64, L"Do you want to save the changes to %s?", file_name());
    text[MAX_PATH + 63] = 0;
    switch (MessageBoxW(g_main, text, APP_NAME, MB_YESNOCANCEL | MB_ICONQUESTION))
    {
    case IDYES:
        return save(FALSE);
    case IDNO:
        return TRUE;
    default:
        return FALSE;
    }
}

static void
open_file(void)
{
    OPENFILENAMEW ofn;
    WCHAR path[MAX_PATH] = L"";

    if (!confirm_discard())
        return;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = L"Spreadsheets (*.sheet, *.xlsx, *.csv)\0*.sheet;*.xlsx;*.csv\0"
                      L"Spreadsheet (*.sheet)\0*.sheet\0Excel workbook (*.xlsx)\0*.xlsx\0"
                      L"CSV (*.csv)\0*.csv\0All files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn))
        load_file(path);
}

static void
new_file(void)
{
    if (!confirm_discard())
        return;
    sheet_clear(&g_sheet);
    g_path[0] = 0;
    reset_view();
}

/* Help -------------------------------------------------------------------- */

static void
help_formulas(void)
{
    MessageBoxW(g_main,
        L"A formula starts with =, as =SUM(A1:A5)*2 or =IF(B2>10,\"high\",\"low\").\n\n"
        L"References: A1, a range A1:C5; $A$1 does not move when the formula is "
        L"copied or filled.\n"
        L"Operators: + - * / ^ (power), & (joins texts), % and the comparisons "
        L"= <> < > <= >=.\n"
        L"Arguments are separated by , or ;\n\n"
        L"Functions: SUM, AVERAGE, MIN, MAX, COUNT, COUNTA, IF, AND, OR, NOT, "
        L"ABS, INT, ROUND, MOD, SQRT, POWER, PI, LEN, LEFT, RIGHT, MID, UPPER, "
        L"LOWER, TRIM, CONCATENATE (CONCAT).\n\n"
        L"Typed in a cell: 12.5, 1E6 and 50% are numbers, TRUE and FALSE are "
        L"booleans, anything else is text; '12 is the text 12.\n\n"
        L"Errors: #DIV/0! (division by zero), #VALUE! (a text where a number "
        L"is needed), #REF! (a reference out of the sheet), #NAME? (an unknown "
        L"name), #NUM! (an invalid number), #CIRC! (a circular reference), "
        L"#ERROR! (a formula that does not parse).",
        L"Formulas", MB_OK | MB_ICONINFORMATION);
}

static void
about(void)
{
    MessageBoxW(g_main,
        L"Spreadsheet\n\n"
        L"A spreadsheet of the ReactOS port to the Sega Dreamcast: 1024 rows "
        L"and 64 columns (A to BL), formulas, bold, italic, alignment and number "
        L"formats; its own file format (.sheet), Excel workbooks (.xlsx, the first "
        L"sheet) and CSV.",
        L"About Spreadsheet", MB_OK | MB_ICONINFORMATION);
}

/* Commands ---------------------------------------------------------------- */

static void
command(UINT id)
{
    edit_commit(0, 0, TRUE);
    switch (id)
    {
    case IDM_NEW: new_file(); break;
    case IDM_OPEN: open_file(); break;
    case IDM_SAVE: save(FALSE); break;
    case IDM_SAVEAS: save(TRUE); break;
    case IDM_EXIT: PostMessageW(g_main, WM_CLOSE, 0, 0); break;
    case IDM_UNDO: undo_step(g_undo, &g_nundo, g_redo, &g_nredo); break;
    case IDM_REDO: undo_step(g_redo, &g_nredo, g_undo, &g_nundo); break;
    case IDM_CUT: copy(TRUE); break;
    case IDM_COPY: copy(FALSE); break;
    case IDM_PASTE: paste(); break;
    case IDM_CLEAR: clear_selection(); break;
    case IDM_EDITCELL: edit_begin(NULL, TRUE); break;
    case IDM_FILLDOWN: fill(TRUE); break;
    case IDM_FILLRIGHT: fill(FALSE); break;
    case IDM_DELROWS: insert_delete(TRUE, FALSE); break;
    case IDM_DELCOLS: insert_delete(FALSE, FALSE); break;
    case IDM_INSROWS: insert_delete(TRUE, TRUE); break;
    case IDM_INSCOLS: insert_delete(FALSE, TRUE); break;
    case IDM_SELECTALL:
        g_actr = g_actc = 0;
        g_endr = SHEET_ROWS - 1;
        g_endc = SHEET_COLS - 1;
        invalidate();
        update_bar();
        break;
    case IDM_HELP_FORMULAS: help_formulas(); break;
    case IDM_ABOUT: about(); break;
    default:
        if (id >= IDM_BOLD && id <= IDM_DEC_LESS)
            apply_format(id);
        break;
    }
}

static void
init_menu(HMENU menu)
{
    CELL *cell = sheet_get(&g_sheet, g_actr, g_actc);
    FORMAT f = cell ? cell->format : default_format();

    EnableMenuItem(menu, IDM_UNDO, g_nundo ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(menu, IDM_REDO, g_nredo ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(menu, IDM_PASTE,
                   IsClipboardFormatAvailable(CF_UNICODETEXT) ? MF_ENABLED : MF_GRAYED);
    CheckMenuItem(menu, IDM_BOLD, f.bold ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(menu, IDM_ITALIC, f.italic ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuRadioItem(menu, IDM_ALIGN_GENERAL, IDM_ALIGN_RIGHT, IDM_ALIGN_GENERAL + f.align,
                       MF_BYCOMMAND);
    CheckMenuItem(menu, IDM_NUM_GENERAL, (f.decimals < 0 && !f.percent) ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(menu, IDM_NUM_0, (f.decimals == 0 && !f.percent) ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(menu, IDM_NUM_1, (f.decimals == 1 && !f.percent) ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(menu, IDM_NUM_2, (f.decimals == 2 && !f.percent) ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(menu, IDM_NUM_3, (f.decimals == 3 && !f.percent) ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(menu, IDM_PCT_0, (f.decimals == 0 && f.percent) ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(menu, IDM_PCT_2, (f.decimals == 2 && f.percent) ? MF_CHECKED : MF_UNCHECKED);
}

/* The grid window --------------------------------------------------------- */

static void
grid_keydown(WPARAM key)
{
    BOOL shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    int r = shift ? g_endr : g_actr, c = shift ? g_endc : g_actc, rows, cols;

    switch (key)
    {
    case VK_UP: move_to(r - 1, c, shift); break;
    case VK_DOWN: move_to(r + 1, c, shift); break;
    case VK_LEFT: move_to(r, c - 1, shift); break;
    case VK_RIGHT: move_to(r, c + 1, shift); break;
    case VK_PRIOR: move_to(r - visible_rows(), c, shift); break;
    case VK_NEXT: move_to(r + visible_rows(), c, shift); break;
    case VK_HOME: move_to(ctrl ? 0 : r, 0, shift); break;
    case VK_END:
        if (ctrl)
        {
            sheet_extent(&g_sheet, &rows, &cols);
            move_to(max(rows - 1, 0), max(cols - 1, 0), shift);
        }
        break;
    case VK_TAB: move_to(g_actr, g_actc + (shift ? -1 : 1), FALSE); break;
    case VK_RETURN: move_to(g_actr + (shift ? -1 : 1), g_actc, FALSE); break;
    case VK_DELETE: clear_selection(); break;
    case VK_F2: edit_begin(NULL, TRUE); break;
    case VK_BACK: edit_begin(L"", FALSE); break;
    }
}

static void
grid_scroll(int bar, WPARAM wp)
{
    SCROLLINFO si;
    int pos = bar == SB_VERT ? g_top : g_left;
    int page = bar == SB_VERT ? visible_rows() : visible_cols();

    switch (LOWORD(wp))
    {
    case SB_LINEUP: pos--; break;
    case SB_LINEDOWN: pos++; break;
    case SB_PAGEUP: pos -= page; break;
    case SB_PAGEDOWN: pos += page; break;
    case SB_TOP: pos = 0; break;
    case SB_BOTTOM: pos = bar == SB_VERT ? SHEET_ROWS : SHEET_COLS; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        si.cbSize = sizeof(si);
        si.fMask = SIF_TRACKPOS;
        GetScrollInfo(g_grid, bar, &si);
        pos = si.nTrackPos;
        break;
    default:
        return;
    }
    if (bar == SB_VERT)
        scroll_to(pos, g_left);
    else
        scroll_to(g_top, pos);
}

static LRESULT CALLBACK
GridProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    int x = (int)(short)LOWORD(lp), y = (int)(short)HIWORD(lp), r, c, w, h;
    PAINTSTRUCT ps;

    switch (msg)
    {
    case WM_CREATE:
        g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | ES_AUTOHSCROLL,
                                 0, 0, 0, 0, hwnd, (HMENU)IDC_EDIT, g_inst, NULL);
        if (!g_edit)
            return -1;
        SendMessageW(g_edit, EM_LIMITTEXT, SHEET_MAX_INPUT, 0);
        g_editproc = (WNDPROC)SetWindowLongPtrW(g_edit, GWLP_WNDPROC, (LONG_PTR)EditProc);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        BeginPaint(hwnd, &ps);
        paint_grid(ps.hdc);
        EndPaint(hwnd, &ps);
        return 0;

    case WM_SIZE:
        update_scrollbars();
        invalidate();
        return 0;

    case WM_VSCROLL:
        grid_scroll(SB_VERT, wp);
        return 0;

    case WM_HSCROLL:
        grid_scroll(SB_HORZ, wp);
        return 0;

    case WM_MOUSEWHEEL:
        scroll_to(g_top - (short)HIWORD(wp) / WHEEL_DELTA * 3, g_left);
        return 0;

    case WM_SETCURSOR:
    {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        if (LOWORD(lp) == HTCLIENT && pt.y < g_headh && pt.x >= g_rowheadw &&
            hit_col_border(pt.x) >= 0)
        {
            SetCursor(LoadCursor(NULL, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }

    case WM_LBUTTONDOWN:
        edit_commit(0, 0, FALSE);
        SetFocus(hwnd);
        if (y < g_headh)
        {
            if (x >= g_rowheadw && (c = hit_col_border(x)) >= 0)
            {
                g_dragcol = c;
                g_dragx0 = x;
                g_dragw0 = col_width(c);
                SetCapture(hwnd);
                return 0;
            }
            if (x < g_rowheadw)
            {
                g_actr = g_actc = 0;
                g_endr = SHEET_ROWS - 1;
                g_endc = SHEET_COLS - 1;
            }
            else
            {
                hit_cell(x, g_headh, &r, &c);
                g_actr = 0;
                g_actc = g_endc = c;
                g_endr = SHEET_ROWS - 1;
            }
        }
        else if (x < g_rowheadw)
        {
            hit_cell(g_rowheadw, y, &r, &c);
            g_actr = g_endr = r;
            g_actc = 0;
            g_endc = SHEET_COLS - 1;
        }
        else
        {
            hit_cell(x, y, &r, &c);
            g_endr = r;
            g_endc = c;
            if (!(wp & MK_SHIFT))
            {
                g_actr = r;
                g_actc = c;
            }
            g_selecting = TRUE;
            SetCapture(hwnd);
        }
        invalidate();
        update_bar();
        return 0;

    case WM_MOUSEMOVE:
        if (g_dragcol >= 0)
        {
            int width = clamp(g_dragw0 + x - g_dragx0, MIN_COLW, MAX_COLW);
            if (width != col_width(g_dragcol))
            {
                g_sheet.colwidth[g_dragcol] = width == DEFAULT_COLW ? 0 : width;
                set_modified();
                update_scrollbars();
                invalidate();
            }
        }
        else if (g_selecting)
        {
            /* past an edge: one more row or column there */
            grid_size(&w, &h);
            if (y >= h && g_endr + 1 < SHEET_ROWS)
                y = h - 1, ensure_visible(g_endr + 1, g_endc);
            if (x >= w && g_endc + 1 < SHEET_COLS)
                x = w - 1, ensure_visible(g_endr, g_endc + 1);
            hit_cell(x, y, &r, &c);
            if (r != g_endr || c != g_endc)
            {
                g_endr = r;
                g_endc = c;
                invalidate();
                update_bar();
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (GetCapture() == hwnd)
            ReleaseCapture();
        g_dragcol = -1;
        g_selecting = FALSE;
        return 0;

    case WM_CAPTURECHANGED:
        g_dragcol = -1;
        g_selecting = FALSE;
        return 0;

    case WM_LBUTTONDBLCLK:
        if (y >= g_headh && x >= g_rowheadw)
        {
            hit_cell(x, y, &r, &c);
            g_actr = g_endr = r;
            g_actc = g_endc = c;
            edit_begin(NULL, TRUE);
        }
        else if (y < g_headh && (c = hit_col_border(x)) >= 0)
        {
            /* the default width back */
            g_sheet.colwidth[c] = 0;
            set_modified();
            update_scrollbars();
            invalidate();
        }
        return 0;

    case WM_KEYDOWN:
        grid_keydown(wp);
        return 0;

    case WM_CHAR:
        /* a character starts the editing (with Ctrl alone it is a command;
           AltGr is Ctrl and Alt) */
        if (wp >= ' ' && wp != 127 &&
            (GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_MENU) < 0))
        {
            WCHAR text[2];
            text[0] = (WCHAR)wp;
            text[1] = 0;
            edit_begin(text, FALSE);
        }
        return 0;

    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS | DLGC_WANTTAB;

    case WM_COMMAND:
        if (LOWORD(wp) == IDC_EDIT && HIWORD(wp) == EN_CHANGE)
            edit_fit();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* The main window --------------------------------------------------------- */

static void
layout(void)
{
    RECT rc, sb;
    int barh = g_rowh + 6, statush, parts[2];

    GetClientRect(g_main, &rc);
    SendMessageW(g_status, WM_SIZE, 0, 0);
    GetWindowRect(g_status, &sb);
    statush = sb.bottom - sb.top;
    parts[0] = max(rc.right - STATS_WIDTH, 80);
    parts[1] = -1;
    SendMessageW(g_status, SB_SETPARTS, 2, (LPARAM)parts);

    MoveWindow(g_ref, 2, 2, REFBOX_WIDTH, barh - 4, TRUE);
    MoveWindow(g_bar, REFBOX_WIDTH + 6, 2, max(rc.right - REFBOX_WIDTH - 8, 10), barh - 4, TRUE);
    MoveWindow(g_grid, 0, barh, rc.right, max(rc.bottom - barh - statush, 0), TRUE);
}

static LRESULT CALLBACK
MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
        g_main = hwnd;
        g_ref = CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", L"A1",
                                WS_CHILD | WS_VISIBLE | SS_CENTER | SS_CENTERIMAGE,
                                0, 0, 0, 0, hwnd, (HMENU)IDC_REF, g_inst, NULL);
        g_bar = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_READONLY,
                                0, 0, 0, 0, hwnd, (HMENU)IDC_BAR, g_inst, NULL);
        g_grid = CreateWindowExW(0, GRID_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                                 WS_HSCROLL | WS_TABSTOP,
                                 0, 0, 0, 0, hwnd, (HMENU)IDC_GRID, g_inst, NULL);
        g_status = CreateStatusWindowW(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, L"", hwnd,
                                       IDC_STATUS);
        if (!g_ref || !g_bar || !g_grid || !g_status)
            return -1;
        SendMessageW(g_ref, WM_SETFONT, (WPARAM)g_fonts[0], FALSE);
        SendMessageW(g_bar, WM_SETFONT, (WPARAM)g_fonts[0], FALSE);
        return 0;

    case WM_SIZE:
        layout();
        return 0;

    case WM_SETFOCUS:
        SetFocus(g_editing ? g_edit : g_grid);
        return 0;

    case WM_COMMAND:
        if (lp == 0 || (HWND)lp == NULL)
        {
            command(LOWORD(wp));
            return 0;
        }
        break;

    case WM_INITMENUPOPUP:
        init_menu((HMENU)wp);
        return 0;

    case WM_CLOSE:
        edit_commit(0, 0, TRUE);
        if (confirm_discard())
            DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* Start ------------------------------------------------------------------- */

static void
create_fonts(void)
{
    NONCLIENTMETRICSW ncm;
    LOGFONTW lf;
    TEXTMETRICW tm;
    HDC hdc;
    SIZE sz;
    int i;

    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0))
        lf = ncm.lfMessageFont;
    else
        GetObjectW(GetStockObject(DEFAULT_GUI_FONT), sizeof(lf), &lf);
    for (i = 0; i < 4; i++)
    {
        lf.lfWeight = (i & 1) ? FW_BOLD : FW_NORMAL;
        lf.lfItalic = (i & 2) ? TRUE : FALSE;
        g_fonts[i] = CreateFontIndirectW(&lf);
        if (!g_fonts[i])
            g_fonts[i] = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }

    hdc = GetDC(NULL);
    SelectObject(hdc, g_fonts[1]);
    GetTextMetricsW(hdc, &tm);
    GetTextExtentPoint32W(hdc, L"0000", 4, &sz);
    ReleaseDC(NULL, hdc);
    g_rowh = tm.tmHeight + 5;
    g_headh = g_rowh;
    g_rowheadw = sz.cx + 10;
}

/* The program's argument: a file to open */
static void
open_argument(void)
{
    WCHAR path[MAX_PATH], *line = GetCommandLineW(), *end;
    size_t len;

    if (*line == '"')
    {
        for (line++; *line && *line != '"'; line++)
            ;
        if (*line)
            line++;
    }
    else
    {
        while (*line > ' ')
            line++;
    }
    while (*line == ' ' || *line == '\t')
        line++;
    if (!*line)
        return;
    if (*line == '"')
    {
        line++;
        end = wcschr(line, '"');
        len = end ? (size_t)(end - line) : wcslen(line);
    }
    else
    {
        len = wcslen(line);
        while (len && (line[len - 1] == ' ' || line[len - 1] == '\t'))
            len--;
    }
    if (!len || len >= MAX_PATH)
        return;
    memcpy(path, line, len * sizeof(WCHAR));
    path[len] = 0;
    load_file(path);
}

int WINAPI
WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nShowCmd)
{
    WNDCLASSEXW wc;
    MSG msg;
    int i;

    g_inst = hInstance;
    InitCommonControls();
    sheet_init(&g_sheet);
    create_fonts();
    g_brheader = CreateSolidBrush(COLOR_HEADER);
    g_brheadsel = CreateSolidBrush(COLOR_HEADSEL);
    g_brselected = CreateSolidBrush(COLOR_SELECTED);
    g_broutside = CreateSolidBrush(COLOR_OUTSIDE);
    g_penheadline = CreatePen(PS_SOLID, 1, COLOR_HEADLINE);
    g_pengrid = CreatePen(PS_SOLID, 1, COLOR_GRIDLINE);

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = GridProc;
    wc.style = CS_DBLCLKS;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = GRID_CLASS;
    if (!RegisterClassExW(&wc))
        return 1;

    wc.style = 0;
    wc.lpfnWndProc = MainProc;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_SHEET));
    wc.hIconSm = LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_SHEET), IMAGE_ICON,
                            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszMenuName = MAKEINTRESOURCEW(IDR_MENU);
    wc.lpszClassName = MAIN_CLASS;
    if (!RegisterClassExW(&wc))
        return 1;
    g_accel = LoadAcceleratorsW(hInstance, MAKEINTRESOURCEW(IDR_ACCEL));

    if (!CreateWindowExW(0, MAIN_CLASS, APP_NAME, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                         CW_USEDEFAULT, 640, 480, NULL, NULL, hInstance, NULL))
    {
        return 1;
    }
    update_title();
    ShowWindow(g_main, (nShowCmd == SW_SHOWNORMAL || nShowCmd == SW_SHOWDEFAULT) ?
                       SW_SHOWMAXIMIZED : nShowCmd);
    UpdateWindow(g_main);
    update_scrollbars();
    update_bar();
    SetFocus(g_grid);
    open_argument();

    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (!(g_editing && msg.hwnd == g_edit) && TranslateAcceleratorW(g_main, g_accel, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    stack_clear(g_undo, &g_nundo);
    stack_clear(g_redo, &g_nredo);
    clip_free();
    sheet_clear(&g_sheet);
    if (g_band)
        DeleteObject(g_band);
    for (i = 0; i < 4; i++)
        DeleteObject(g_fonts[i]);
    DeleteObject(g_brheader);
    DeleteObject(g_brheadsel);
    DeleteObject(g_brselected);
    DeleteObject(g_broutside);
    DeleteObject(g_penheadline);
    DeleteObject(g_pengrid);
    return (int)msg.wParam;
}
