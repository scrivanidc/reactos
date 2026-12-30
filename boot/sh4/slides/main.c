/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: the program (ROADMAP-SH4.md stage 8)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The window: the list of slides on the left, the slide being edited, and
 * under it the boxes of its title and text (a paragraph a line, the tabs
 * that start it its level). What is typed is in the slide at once. The
 * show is a window of the whole screen, drawn into a bitmap of it.
 *
 * Undo: in a box with the focus, its own undo of the typing; else the
 * last change of the slides (UNDO_DEPTH of them, each a copy of the
 * slides; the pictures are kept by doc.c, never removed).
 */

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>
#include "slides.h"
#include "render.h"
#include "resource.h"

#define APP_NAME        L"Presentation"
#define MAIN_CLASS      L"DcSlidesMain"
#define PREVIEW_CLASS   L"DcSlidesPreview"
#define SHOW_CLASS      L"DcSlidesShow"
#define LIST_WIDTH      150
#define ITEM_HEIGHT     42
#define SKETCH_W        44
#define SKETCH_H        33
#define LABEL_WIDTH     36
#define TEXT_LINES      6
#define UNDO_DEPTH      30
#define MAX_PARAGRAPHS  512

typedef struct SNAP
{
    SLIDE *slides;
    int count, cur;
} SNAP;

static HINSTANCE g_inst;
static HWND g_main, g_list, g_preview, g_title, g_text, g_status, g_ltitle, g_ltext, g_show;
static HWND g_lastfocus;            /* the control with the focus when the window was left */
static HFONT g_font;
static HACCEL g_accel;
static int g_lineh;

static DOC g_doc;
static int g_cur;
static WCHAR g_path[MAX_PATH];
static BOOL g_modified, g_loading;
static BOOL g_foreign;              /* a .pptx of another program: saving it over loses what was not read */
static BOOL g_showonly;             /* started with /show: the show of a file, then the end */
static SNAP *g_undo[UNDO_DEPTH], *g_redo[UNDO_DEPTH];
static int g_nundo, g_nredo;
static WNDPROC g_titleproc, g_textproc;
static COLORREF g_custom[16];

static HBITMAP g_prevbmp;
static int g_prevw, g_prevh;
static RECT g_prevslide;            /* where the slide is in the preview */

static int g_showidx, g_showend, g_blank, g_shownum;
static HBITMAP g_showbmp;
static int g_showw, g_showh;

static const WCHAR *layout_names[LAYOUT_COUNT] = { L"Title Slide", L"Title and Content",
                                                   L"Picture Slide" };

static SLIDE *
cur_slide(void)
{
    return &g_doc.slides[g_cur];
}

static WCHAR *
window_text(HWND hwnd)
{
    int n = GetWindowTextLengthW(hwnd);
    WCHAR *s = malloc((n + 1) * sizeof(WCHAR));
    if (s)
    {
        s[0] = 0;
        GetWindowTextW(hwnd, s, n + 1);
    }
    return s;
}

/* The title bar, the status bar, the list --------------------------------- */

static const WCHAR *
file_name(void)
{
    const WCHAR *p;
    if (!g_path[0])
        return L"Untitled";
    p = wcsrchr(g_path, '\\');
    return p ? p + 1 : g_path;
}

static void
update_title(void)
{
    WCHAR text[MAX_PATH + 32];
    _snwprintf(text, MAX_PATH + 32, L"%s%s - %s", file_name(), g_modified ? L"*" : L"", APP_NAME);
    text[MAX_PATH + 31] = 0;
    SetWindowTextW(g_main, text);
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
update_status(void)
{
    WCHAR text[160];
    const SLIDE *s = cur_slide();
    int n;

    n = _snwprintf(text, 160, L"Slide %d of %d    %s", g_cur + 1, g_doc.count,
                   layout_names[s->layout >= 0 && s->layout < LAYOUT_COUNT ? s->layout : 1]);
    if (n > 0 && s->picture >= 0 && s->picture < g_doc.npictures)
    {
        _snwprintf(text + n, 160 - n, L"    Picture %d x %d", g_doc.pictures[s->picture].width,
                   g_doc.pictures[s->picture].height);
    }
    text[159] = 0;
    SendMessageW(g_status, SB_SETTEXTW, 0, (LPARAM)text);
}

static void
invalidate_item(int i)
{
    RECT rc;
    if (SendMessageW(g_list, LB_GETITEMRECT, i, (LPARAM)&rc) != LB_ERR)
        InvalidateRect(g_list, &rc, FALSE);
}

static void
refresh_list(void)
{
    int i;
    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < g_doc.count; i++)
        SendMessageW(g_list, LB_ADDSTRING, 0, (LPARAM)i);
    SendMessageW(g_list, LB_SETCURSEL, g_cur, 0);
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_list, NULL, TRUE);
}

/* The edit boxes show the text of a slide with CR LF lines */
static void
load_edits(void)
{
    const wchar_t *t = slide_text(cur_slide());
    size_t n = wcslen(t), i, o = 0;
    WCHAR *buf = malloc((n * 2 + 1) * sizeof(WCHAR));

    g_loading = TRUE;
    SetWindowTextW(g_title, slide_title(cur_slide()));
    if (buf)
    {
        for (i = 0; i < n; i++)
        {
            if (t[i] == '\n')
                buf[o++] = '\r';
            buf[o++] = t[i];
        }
        buf[o] = 0;
        SetWindowTextW(g_text, buf);
        free(buf);
    }
    SendMessageW(g_title, EM_EMPTYUNDOBUFFER, 0, 0);
    SendMessageW(g_text, EM_EMPTYUNDOBUFFER, 0, 0);
    g_loading = FALSE;
}

static void
select_slide(int i)
{
    if (i < 0)
        i = 0;
    if (i >= g_doc.count)
        i = g_doc.count - 1;
    g_cur = i;
    SendMessageW(g_list, LB_SETCURSEL, i, 0);
    load_edits();
    InvalidateRect(g_preview, NULL, FALSE);
    update_status();
}

/* A slide was changed in what the preview and the list show */
static void
slide_changed(void)
{
    set_modified();
    InvalidateRect(g_preview, NULL, FALSE);
    invalidate_item(g_cur);
    update_status();
}

/* Slides were added, removed or moved */
static void
slides_changed(void)
{
    set_modified();
    refresh_list();
    select_slide(g_cur);
}

/* Undo -------------------------------------------------------------------- */

static void
snap_free(SNAP *s)
{
    int i;
    if (!s)
        return;
    for (i = 0; i < s->count; i++)
        slide_free(&s->slides[i]);
    free(s->slides);
    free(s);
}

static SNAP *
snap_take(void)
{
    SNAP *s = calloc(1, sizeof(*s));
    int i;

    if (!s)
        return NULL;
    s->slides = calloc(g_doc.count ? g_doc.count : 1, sizeof(SLIDE));
    if (!s->slides)
    {
        free(s);
        return NULL;
    }
    for (i = 0; i < g_doc.count; i++)
    {
        if (slide_copy(&s->slides[i], &g_doc.slides[i]))
        {
            s->count = i;
            snap_free(s);
            return NULL;
        }
    }
    s->count = g_doc.count;
    s->cur = g_cur;
    return s;
}

static void
stack_push(SNAP **stack, int *n, SNAP *s)
{
    if (*n == UNDO_DEPTH)
    {
        snap_free(stack[0]);
        memmove(stack, stack + 1, (UNDO_DEPTH - 1) * sizeof(*stack));
        (*n)--;
    }
    stack[(*n)++] = s;
}

static void
stack_clear(SNAP **stack, int *n)
{
    while (*n)
        snap_free(stack[--*n]);
}

/* Before a change of the slides */
static void
record(void)
{
    SNAP *s = snap_take();
    if (!s)
        return;
    stack_push(g_undo, &g_nundo, s);
    stack_clear(g_redo, &g_nredo);
    /* the next undo is this change, not the typing before it */
    SendMessageW(g_title, EM_EMPTYUNDOBUFFER, 0, 0);
    SendMessageW(g_text, EM_EMPTYUNDOBUFFER, 0, 0);
}

static void
undo_step(SNAP **from, int *nfrom, SNAP **to, int *nto)
{
    SNAP *now, *s;
    int i;

    if (!*nfrom)
        return;
    now = snap_take();
    if (!now)
        return;
    stack_push(to, nto, now);
    s = from[--*nfrom];
    for (i = 0; i < g_doc.count; i++)
        slide_free(&g_doc.slides[i]);
    free(g_doc.slides);
    g_doc.slides = s->slides;
    g_doc.count = s->count;
    g_doc.cap = s->count ? s->count : 1;
    g_cur = s->cur;
    free(s);
    slides_changed();
}

static void
clear_undo(void)
{
    stack_clear(g_undo, &g_nundo);
    stack_clear(g_redo, &g_nredo);
}

/* Slides ------------------------------------------------------------------ */

static void
new_slide(BOOL duplicate)
{
    SLIDE like;
    int at;

    record();
    like = *cur_slide();
    if (!duplicate)
    {
        like.title = like.text = NULL;
        like.picture = -1;
        like.layout = LAYOUT_CONTENT;
    }
    at = doc_insert(&g_doc, g_cur + 1, &like);
    if (at < 0)
    {
        MessageBoxW(g_main, g_doc.count >= MAX_SLIDES ? L"A presentation has 999 slides at most." :
                    L"Not enough memory for a slide.", APP_NAME, MB_OK | MB_ICONERROR);
        return;
    }
    g_cur = at;
    slides_changed();
    SetFocus(g_title);
}

static void
delete_slide(void)
{
    if (g_doc.count <= 1)
        return;
    record();
    doc_delete(&g_doc, g_cur);
    if (g_cur >= g_doc.count)
        g_cur = g_doc.count - 1;
    slides_changed();
}

static void
move_slide(int by)
{
    int to = g_cur + by;
    if (to < 0 || to >= g_doc.count)
        return;
    record();
    doc_move(&g_doc, g_cur, to);
    g_cur = to;
    slides_changed();
}

static void
set_layout(int layout)
{
    if (cur_slide()->layout == layout)
        return;
    record();
    cur_slide()->layout = layout;
    slide_changed();
}

static BOOL
pick_color(COLORREF *color)
{
    CHOOSECOLORW cc;
    memset(&cc, 0, sizeof(cc));
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = g_main;
    cc.rgbResult = *color;
    cc.lpCustColors = g_custom;
    cc.Flags = CC_RGBINIT | CC_FULLOPEN;
    if (!ChooseColorW(&cc))
        return FALSE;
    *color = cc.rgbResult;
    return TRUE;
}

static void
choose_background(void)
{
    COLORREF c = (COLORREF)cur_slide()->background;
    if (!pick_color(&c))
        return;
    record();
    cur_slide()->background = c;
    slide_changed();
}

static void
choose_text_color(void)
{
    COLORREF c = (COLORREF)slide_text_color(cur_slide());
    if (!pick_color(&c))
        return;
    record();
    cur_slide()->color = c;
    slide_changed();
}

static void
apply_to_all(void)
{
    const SLIDE *s = cur_slide();
    unsigned long bg = s->background, color = s->color;
    int i;
    record();
    for (i = 0; i < g_doc.count; i++)
    {
        g_doc.slides[i].background = bg;
        g_doc.slides[i].color = color;
    }
    set_modified();
    InvalidateRect(g_list, NULL, FALSE);
    InvalidateRect(g_preview, NULL, FALSE);
}

static void
error_box(const WCHAR *format, const WCHAR *path)
{
    WCHAR text[MAX_PATH + 200];
    _snwprintf(text, MAX_PATH + 200, format, path);
    text[MAX_PATH + 199] = 0;
    MessageBoxW(g_main, text, APP_NAME, MB_OK | MB_ICONERROR);
}

static void
insert_picture(void)
{
    OPENFILENAMEW ofn;
    WCHAR path[MAX_PATH] = L"";
    HCURSOR cursor;
    int r;

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = L"Pictures (*.png, *.jpg, *.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0"
                      L"All files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn))
        return;
    cursor = SetCursor(LoadCursor(NULL, IDC_WAIT));
    r = doc_add_picture(&g_doc, path);
    SetCursor(cursor);
    switch (r)
    {
    case DOC_CANNOTOPEN:
        error_box(L"Cannot open %s.", path);
        return;
    case DOC_BADPICTURE:
        error_box(L"%s is not a PNG, JPEG or BMP picture that can be read (a compressed BMP "
                  L"is not read), or it is damaged.", path);
        return;
    case DOC_TOOLARGE:
        error_box(L"%s is too large.", path);
        return;
    case DOC_NOMEMORY:
        error_box(L"Not enough memory to read %s.", path);
        return;
    case DOC_CANNOTWRITE:
        error_box(L"The picture %s cannot be kept: the temporary file cannot be written.", path);
        return;
    }
    if (r < 0)
        return;
    record();
    cur_slide()->picture = r;
    slide_changed();
}

static void
remove_picture(void)
{
    if (cur_slide()->picture < 0)
        return;
    record();
    cur_slide()->picture = -1;
    slide_changed();
}

/* Tab and Shift+Tab: the paragraphs of the selection a level in or out */
static void
indent(int dir)
{
    WCHAR *t = window_text(g_text);
    DWORD start = 0, end = 0;
    int starts[MAX_PARAGRAPHS], n = 0, i, delta = 0, first = 0;
    size_t len, p;

    if (!t)
        return;
    SendMessageW(g_text, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
    len = wcslen(t);
    if (start > len)
        start = (DWORD)len;
    if (end > len)
        end = (DWORD)len;
    p = start;
    while (p > 0 && t[p - 1] != '\n')
        p--;
    for (;;)
    {
        if (n < MAX_PARAGRAPHS)
            starts[n++] = (int)p;
        while (p < len && t[p] != '\n')
            p++;
        if (p >= len || p + 1 > (end > start ? end - 1 : end))
            break;
        p++;
    }
    for (i = n - 1; i >= 0; i--)
    {
        int at = starts[i], tabs = 0, change = 0;
        while (t[at + tabs] == '\t')
            tabs++;
        if (dir > 0 && tabs < MAX_LEVEL)
        {
            SendMessageW(g_text, EM_SETSEL, at, at);
            SendMessageW(g_text, EM_REPLACESEL, TRUE, (LPARAM)L"\t");
            change = 1;
        }
        else if (dir < 0 && tabs)
        {
            SendMessageW(g_text, EM_SETSEL, at, at + 1);
            SendMessageW(g_text, EM_REPLACESEL, TRUE, (LPARAM)L"");
            change = -1;
        }
        delta += change;
        if (i == 0)
            first = change;
    }
    free(t);
    if (start == end)
    {
        int pos = (int)start + first;
        if (pos < starts[0])
            pos = starts[0];
        SendMessageW(g_text, EM_SETSEL, pos, pos);
    }
    else
    {
        SendMessageW(g_text, EM_SETSEL, starts[0], (int)end + delta);
    }
}

/* Files ------------------------------------------------------------------- */

static BOOL
has_extension(const WCHAR *path, const WCHAR *ext)
{
    size_t n = wcslen(path), e = wcslen(ext);
    return n > e && !_wcsicmp(path + n - e, ext);
}

static void
reset_view(void)
{
    clear_undo();
    render_forget();
    g_cur = 0;
    g_modified = FALSE;
    update_title();
    refresh_list();
    select_slide(0);
}

static void
new_presentation(void)
{
    doc_free(&g_doc);
    doc_init(&g_doc);
    if (doc_insert(&g_doc, 0, NULL) < 0)
    {
        MessageBoxW(g_main, L"Not enough memory.", APP_NAME, MB_OK | MB_ICONERROR);
        ExitProcess(1);
    }
    g_doc.slides[0].layout = LAYOUT_TITLE;
    g_path[0] = 0;
    g_foreign = FALSE;
    reset_view();
}

/* A PowerPoint presentation, show or template: read as a .pptx */
static BOOL
is_pptx(const WCHAR *path)
{
    return has_extension(path, L".pptx") || has_extension(path, L".ppsx") ||
           has_extension(path, L".pptm") || has_extension(path, L".potx");
}

/* What was not read of a PowerPoint presentation */
static void
pptx_notes(int notes, int lost)
{
    WCHAR text[1024] = L"";
    size_t len;

    if (notes & PPTX_FOREIGN)
        wcscat(text, L"This presentation was made by another program. Its titles, text, pictures "
                     L"and colors were read; its animations, transitions, notes, shapes, charts "
                     L"and the design of its slides were not.\n\n");
    if (notes & PPTX_MORE_PICTURES)
        wcscat(text, L"A slide with more than one picture keeps the largest.\n\n");
    if (notes & PPTX_PICTURES_LOST)
    {
        len = wcslen(text);
        _snwprintf(text + len, 1024 - len,
                   L"%d %s of a kind this program does not read (EMF, WMF, GIF, SVG or TIFF) "
                   L"or damaged, and left out.\n\n", lost,
                   lost == 1 ? L"picture is" : L"pictures are");
        text[1023] = 0;
    }
    if (notes & PPTX_MORE_SLIDES)
        wcscat(text, L"Only the first 999 slides were read.\n\n");
    len = wcslen(text);
    if (len < 2)
        return;
    text[len - 2] = 0;
    MessageBoxW(g_main, text, APP_NAME, MB_OK | MB_ICONINFORMATION);
}

static BOOL
load_file(const WCHAR *path)
{
    HCURSOR cursor;
    int r, notes = 0, lost = 0;
    BOOL pptx = is_pptx(path);

    if (has_extension(path, L".ppt") || has_extension(path, L".pps"))
    {
        error_box(L"%s is a PowerPoint 97-2003 presentation, which this program cannot read. "
                  L"Save it as a PowerPoint presentation (.pptx).", path);
        return FALSE;
    }
    if (has_extension(path, L".odp"))
    {
        error_box(L"%s is an OpenDocument presentation, which this program cannot read. "
                  L"Save it as a PowerPoint presentation (.pptx).", path);
        return FALSE;
    }
    cursor = SetCursor(LoadCursor(NULL, IDC_WAIT));
    r = pptx ? pptx_load(&g_doc, path, &notes, &lost) : doc_load(&g_doc, path);
    SetCursor(cursor);
    switch (r)
    {
    case DOC_OK:
        break;
    case DOC_CANNOTOPEN:
        error_box(L"Cannot open %s.", path);
        return FALSE;
    case DOC_NOMEMORY:
        error_box(L"Not enough memory to open %s.", path);
        return FALSE;
    case DOC_TOOLARGE:
        error_box(L"%s is too large to open.", path);
        return FALSE;
    default:
        error_box(pptx ? L"%s is not a PowerPoint presentation, or it is damaged." :
                         L"%s is not a presentation file, or it is damaged.", path);
        return FALSE;
    }
    lstrcpynW(g_path, path, MAX_PATH);
    g_foreign = pptx && (notes & PPTX_FOREIGN);
    reset_view();
    if (pptx && !g_showonly)
        pptx_notes(notes, lost);
    return TRUE;
}

static BOOL
save_file(const WCHAR *path)
{
    HCURSOR cursor = SetCursor(LoadCursor(NULL, IDC_WAIT));
    int r = has_extension(path, L".pptx") ? pptx_save(&g_doc, path, render_text_fit) :
                                           doc_save(&g_doc, path);
    SetCursor(cursor);
    switch (r)
    {
    case DOC_OK:
        break;
    case DOC_NOMEMORY:
        error_box(L"Not enough memory to write %s.", path);
        return FALSE;
    case DOC_BADFILE:
        error_box(L"A picture of the presentation cannot be read: %s was not written.", path);
        return FALSE;
    default:
        error_box(L"Cannot write %s.", path);
        return FALSE;
    }
    lstrcpynW(g_path, path, MAX_PATH);
    g_modified = FALSE;
    g_foreign = FALSE;
    update_title();
    return TRUE;
}

static BOOL
save(BOOL as)
{
    OPENFILENAMEW ofn;
    WCHAR path[MAX_PATH], text[MAX_PATH + 320], *dot;

    if (!as && g_path[0])
    {
        /* a show or a template of PowerPoint is saved as a .pptx */
        if (is_pptx(g_path) && !has_extension(g_path, L".pptx"))
        {
            as = TRUE;
        }
        else if (g_foreign && has_extension(g_path, L".pptx"))
        {
            _snwprintf(text, MAX_PATH + 320,
                       L"%s was made by another program. Saved here, it keeps only what this "
                       L"program read of it: the titles, the text, a picture of each slide and "
                       L"the colors.\n\nYes replaces the file; No saves the presentation under "
                       L"another name.", file_name());
            text[MAX_PATH + 319] = 0;
            switch (MessageBoxW(g_main, text, APP_NAME, MB_YESNOCANCEL | MB_ICONWARNING))
            {
            case IDYES:
                break;
            case IDNO:
                as = TRUE;
                break;
            default:
                return FALSE;
            }
        }
        if (!as)
            return save_file(g_path);
    }
    lstrcpynW(path, g_path, MAX_PATH);
    if (is_pptx(path) && !has_extension(path, L".pptx") && (dot = wcsrchr(path, '.')) != NULL)
        *dot = 0;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = L"Presentation (*.slides)\0*.slides\0"
                      L"PowerPoint presentation (*.pptx)\0*.pptx\0";
    ofn.nFilterIndex = is_pptx(g_path) ? 2 : 1;
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetSaveFileNameW(&ofn))
        return FALSE;
    if (is_pptx(path) && !has_extension(path, L".pptx") && (dot = wcsrchr(path, '.')) != NULL)
        *dot = 0;
    if (!wcschr(path + ofn.nFileOffset, '.') && wcslen(path) + 8 < MAX_PATH)
        wcscat(path, ofn.nFilterIndex == 2 ? L".pptx" : L".slides");
    return save_file(path);
}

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
    ofn.lpstrFilter = L"Presentations (*.slides, *.pptx)\0*.slides;*.pptx;*.ppsx;*.pptm;*.potx\0"
                      L"Presentation (*.slides)\0*.slides\0"
                      L"PowerPoint presentation (*.pptx)\0*.pptx;*.ppsx;*.pptm;*.potx\0"
                      L"All files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn))
        load_file(path);
}

/* The show ---------------------------------------------------------------- */

static void
show_start(int from)
{
    if (g_show)
        return;
    g_showidx = from < 0 ? 0 : from >= g_doc.count ? g_doc.count - 1 : from;
    g_showend = g_blank = g_shownum = 0;
    g_show = CreateWindowExW(WS_EX_TOPMOST, SHOW_CLASS, L"Slide Show", WS_POPUP, 0, 0,
                             GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                             g_main, NULL, g_inst, NULL);
    if (!g_show)
        return;
    ShowWindow(g_show, SW_SHOW);
    UpdateWindow(g_show);
    SetForegroundWindow(g_show);
    SetFocus(g_show);
}

static void
show_next(void)
{
    if (g_blank)
        g_blank = 0;
    else if (g_showend)
    {
        DestroyWindow(g_show);
        return;
    }
    else if (g_showidx < g_doc.count - 1)
        g_showidx++;
    else
        g_showend = 1;
    InvalidateRect(g_show, NULL, FALSE);
}

static void
show_prev(void)
{
    if (g_blank)
        g_blank = 0;
    else if (g_showend)
        g_showend = 0;
    else if (g_showidx > 0)
        g_showidx--;
    InvalidateRect(g_show, NULL, FALSE);
}

static void
show_go(int i)
{
    g_blank = g_showend = 0;
    g_showidx = i < 0 ? 0 : i >= g_doc.count ? g_doc.count - 1 : i;
    InvalidateRect(g_show, NULL, FALSE);
}

static void
show_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps), mem;
    RECT rc, slide;
    HGDIOBJ old;

    GetClientRect(hwnd, &rc);
    if (!g_showbmp || g_showw != rc.right || g_showh != rc.bottom)
    {
        if (g_showbmp)
            DeleteObject(g_showbmp);
        g_showbmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        g_showw = rc.right;
        g_showh = rc.bottom;
    }
    mem = CreateCompatibleDC(hdc);
    if (!g_showbmp || !mem)
    {
        /* without the memory for a bitmap: straight to the screen */
        if (mem)
            DeleteDC(mem);
        FillRect(hdc, &rc, GetStockObject(BLACK_BRUSH));
        render_fit(&rc, &slide);
        if (!g_blank && !g_showend)
            render_slide(hdc, &g_doc, &g_doc.slides[g_showidx], &slide, FALSE);
        EndPaint(hwnd, &ps);
        return;
    }
    old = SelectObject(mem, g_showbmp);
    FillRect(mem, &rc, GetStockObject(g_blank == 2 ? WHITE_BRUSH : BLACK_BRUSH));
    if (g_showend)
    {
        SelectObject(mem, g_font);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(160, 160, 160));
        DrawTextW(mem, L"End of the slide show. Click or press a key to leave it.", -1, &rc,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    else if (!g_blank)
    {
        render_fit(&rc, &slide);
        render_slide(mem, &g_doc, &g_doc.slides[g_showidx], &slide, FALSE);
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK
ShowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        show_paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR:
        SetCursor(NULL);
        return TRUE;
    case WM_KEYDOWN:
        if (wp >= '0' && wp <= '9')
        {
            if (g_shownum < 1000)
                g_shownum = g_shownum * 10 + (int)(wp - '0');
            return 0;
        }
        if (wp >= VK_NUMPAD0 && wp <= VK_NUMPAD9)
        {
            if (g_shownum < 1000)
                g_shownum = g_shownum * 10 + (int)(wp - VK_NUMPAD0);
            return 0;
        }
        switch (wp)
        {
        case VK_ESCAPE:
            DestroyWindow(hwnd);
            break;
        case VK_RETURN:
            if (g_shownum)
                show_go(g_shownum - 1);
            else
                show_next();
            break;
        case VK_RIGHT:
        case VK_DOWN:
        case VK_NEXT:
        case VK_SPACE:
        case 'N':
            show_next();
            break;
        case VK_LEFT:
        case VK_UP:
        case VK_PRIOR:
        case VK_BACK:
        case 'P':
            show_prev();
            break;
        case VK_HOME:
            show_go(0);
            break;
        case VK_END:
            show_go(g_doc.count - 1);
            break;
        case 'B':
        case 0xBE:                  /* VK_OEM_PERIOD */
            g_blank = g_blank == 1 ? 0 : 1;
            InvalidateRect(hwnd, NULL, FALSE);
            break;
        case 'W':
        case 0xBC:                  /* VK_OEM_COMMA */
            g_blank = g_blank == 2 ? 0 : 2;
            InvalidateRect(hwnd, NULL, FALSE);
            break;
        default:
            if (g_showend)
                DestroyWindow(hwnd);
            break;
        }
        g_shownum = 0;
        return 0;
    case WM_LBUTTONDOWN:
        show_next();
        return 0;
    case WM_RBUTTONDOWN:
        show_prev();
        return 0;
    case WM_CONTEXTMENU:
        return 0;
    case WM_MOUSEWHEEL:
        if ((short)HIWORD(wp) > 0)
            show_prev();
        else
            show_next();
        return 0;
    case WM_DESTROY:
        if (g_showbmp)
            DeleteObject(g_showbmp);
        g_showbmp = NULL;
        g_show = NULL;
        /* the editor at the slide the show ended on */
        if (!g_showend)
            select_slide(g_showidx);
        if (g_showonly)
            PostMessageW(g_main, WM_CLOSE, 0, 0);
        else
            SetForegroundWindow(g_main);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* The slide being edited -------------------------------------------------- */

static void
preview_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps), mem;
    RECT rc, area, shadow;
    HGDIOBJ old;

    GetClientRect(hwnd, &rc);
    if (!g_prevbmp || g_prevw != rc.right || g_prevh != rc.bottom)
    {
        if (g_prevbmp)
            DeleteObject(g_prevbmp);
        g_prevbmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        g_prevw = rc.right;
        g_prevh = rc.bottom;
    }
    mem = g_prevbmp ? CreateCompatibleDC(hdc) : NULL;
    if (!mem)
    {
        FillRect(hdc, &rc, GetSysColorBrush(COLOR_APPWORKSPACE));
        EndPaint(hwnd, &ps);
        return;
    }
    old = SelectObject(mem, g_prevbmp);
    FillRect(mem, &rc, GetSysColorBrush(COLOR_APPWORKSPACE));
    area = rc;
    InflateRect(&area, -8, -8);
    if (area.right > area.left && area.bottom > area.top)
    {
        render_fit(&area, &g_prevslide);
        shadow = g_prevslide;
        OffsetRect(&shadow, 3, 3);
        FillRect(mem, &shadow, GetSysColorBrush(COLOR_3DDKSHADOW));
        render_slide(mem, &g_doc, cur_slide(), &g_prevslide, TRUE);
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK
PreviewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        preview_paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
    {
        int w = g_prevslide.right - g_prevslide.left, h = g_prevslide.bottom - g_prevslide.top;
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (w > 0 && h > 0 &&
            render_on_title(cur_slide(), (x - g_prevslide.left) * SLIDE_W / w,
                            (y - g_prevslide.top) * SLIDE_H / h))
        {
            SetFocus(g_title);
        }
        else
        {
            SetFocus(g_text);
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        show_start(g_cur);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* The boxes of the title and the text ------------------------------------- */

static LRESULT CALLBACK
TitleProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_TAB))
    {
        SetFocus(wp == VK_TAB && GetKeyState(VK_SHIFT) < 0 ? g_list : g_text);
        return 0;
    }
    if (msg == WM_CHAR && (wp == '\r' || wp == '\t'))
        return 0;
    return CallWindowProcW(g_titleproc, hwnd, msg, wp, lp);
}

static LRESULT CALLBACK
TextProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_KEYDOWN && wp == VK_TAB && GetKeyState(VK_CONTROL) >= 0)
    {
        indent(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
        return 0;
    }
    if (msg == WM_CHAR && wp == '\t')
        return 0;
    return CallWindowProcW(g_textproc, hwnd, msg, wp, lp);
}

static void
edit_changed(HWND edit)
{
    WCHAR *t;
    int r;

    if (g_loading)
        return;
    t = window_text(edit);
    if (!t)
        return;
    r = edit == g_title ? slide_set_title(cur_slide(), t) : slide_set_text(cur_slide(), t);
    free(t);
    if (r)
        return;
    slide_changed();
}

/* The list of slides ------------------------------------------------------ */

static void
draw_item(const DRAWITEMSTRUCT *di)
{
    HDC hdc = di->hDC;
    RECT rc = di->rcItem, r;
    BOOL selected = (di->itemState & ODS_SELECTED) != 0;
    WCHAR num[8];
    const SLIDE *s;
    HGDIOBJ old;

    if (di->itemID == (UINT)-1 || di->itemID >= (UINT)g_doc.count)
    {
        if (di->itemState & ODS_FOCUS)
            DrawFocusRect(hdc, &rc);
        return;
    }
    s = &g_doc.slides[di->itemID];
    FillRect(hdc, &rc, GetSysColorBrush(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    old = SelectObject(hdc, g_font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    _snwprintf(num, 8, L"%u", di->itemID + 1);
    num[7] = 0;
    SetRect(&r, rc.left, rc.top + 3, rc.left + 22, rc.bottom);
    DrawTextW(hdc, num, -1, &r, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

    SetRect(&r, rc.left + 26, rc.top + (ITEM_HEIGHT - SKETCH_H) / 2, rc.left + 26 + SKETCH_W,
            rc.top + (ITEM_HEIGHT - SKETCH_H) / 2 + SKETCH_H);
    render_sketch(hdc, s, &r);
    InflateRect(&r, 1, 1);
    FrameRect(hdc, &r, GetSysColorBrush(COLOR_3DSHADOW));

    SetRect(&r, rc.left + 26 + SKETCH_W + 6, rc.top + 3, rc.right - 2, rc.bottom - 3);
    if (slide_title(s)[0])
    {
        DrawTextW(hdc, slide_title(s), -1, &r, DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS |
                  DT_NOPREFIX);
    }
    else
    {
        SetTextColor(hdc, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_GRAYTEXT));
        DrawTextW(hdc, L"(no title)", -1, &r, DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(hdc, old);
    if (di->itemState & ODS_FOCUS)
        DrawFocusRect(hdc, &rc);
}

/* Help -------------------------------------------------------------------- */

static void
help_use(void)
{
    MessageBoxW(g_main,
        L"Each slide has a title and a text: type them in the boxes under the slide. "
        L"Each line of the text is a point; Tab makes the line a point under the one "
        L"before it, Shift+Tab takes it back.\n\n"
        L"Layouts (Slide menu): Title Slide, the title and a subtitle in the middle; "
        L"Title and Content, the title at the top, the points, a picture at their right; "
        L"Picture Slide, the picture on the whole slide, the title its caption.\n\n"
        L"Insert Picture puts a PNG, JPEG or BMP picture in the slide, kept in the "
        L"presentation file; a larger one is made 640 by 480 at most.\n\n"
        L"The show (F5, or a double click on the slide): the next slide with a click, Space, "
        L"Enter, the right or down arrow or Page Down; back with the right button, the left "
        L"or up arrow, Page Up or Backspace; a number and Enter goes to that slide; B or W "
        L"makes the screen black or white; Esc ends it.\n\n"
        L"Undo (Ctrl+Z) undoes the typing in the box with the focus, then the changes "
        L"of the slides.\n\n"
        L"Files: a presentation of its own (.slides), or PowerPoint's (.pptx). Of a "
        L"PowerPoint presentation the titles, text, a picture of each slide and the colors "
        L"are read; one saved as .pptx opens in PowerPoint and LibreOffice.",
        L"Using Presentation", MB_OK | MB_ICONINFORMATION);
}

static void
about(void)
{
    MessageBoxW(g_main,
        L"Presentation\n\n"
        L"A presentation program of the ReactOS port to the Sega Dreamcast: slides with "
        L"a title, points and a picture (PNG, JPEG or BMP), a background and a text color, "
        L"a show on the whole screen. Its file (.slides) is a ZIP archive of the text of "
        L"the slides and their pictures; it also reads and writes PowerPoint presentations "
        L"(.pptx).",
        L"About Presentation", MB_OK | MB_ICONINFORMATION);
}

/* Commands ---------------------------------------------------------------- */

static HWND
focused_edit(void)
{
    HWND f = GetFocus();
    return (f == g_title || f == g_text) ? f : NULL;
}

static void
command(UINT id)
{
    HWND edit = focused_edit();

    switch (id)
    {
    case IDM_NEW:
        if (confirm_discard())
            new_presentation();
        break;
    case IDM_OPEN: open_file(); break;
    case IDM_SAVE: save(FALSE); break;
    case IDM_SAVEAS: save(TRUE); break;
    case IDM_EXIT: PostMessageW(g_main, WM_CLOSE, 0, 0); break;
    case IDM_UNDO:
        if (edit && SendMessageW(edit, EM_CANUNDO, 0, 0))
        {
            SendMessageW(edit, EM_UNDO, 0, 0);
            SendMessageW(edit, EM_EMPTYUNDOBUFFER, 0, 0);
        }
        else
        {
            undo_step(g_undo, &g_nundo, g_redo, &g_nredo);
        }
        break;
    case IDM_REDO: undo_step(g_redo, &g_nredo, g_undo, &g_nundo); break;
    case IDM_CUT: if (edit) SendMessageW(edit, WM_CUT, 0, 0); break;
    case IDM_COPY: if (edit) SendMessageW(edit, WM_COPY, 0, 0); break;
    case IDM_PASTE: if (edit) SendMessageW(edit, WM_PASTE, 0, 0); break;
    case IDM_SELECTALL: if (edit) SendMessageW(edit, EM_SETSEL, 0, -1); break;
    case IDM_NEWSLIDE: new_slide(FALSE); break;
    case IDM_DUPLICATE: new_slide(TRUE); break;
    case IDM_DELETESLIDE: delete_slide(); break;
    case IDM_MOVEUP: move_slide(-1); break;
    case IDM_MOVEDOWN: move_slide(1); break;
    case IDM_PREV: select_slide(g_cur - 1); break;
    case IDM_NEXT: select_slide(g_cur + 1); break;
    case IDM_LAYOUT_TITLE: set_layout(LAYOUT_TITLE); break;
    case IDM_LAYOUT_CONTENT: set_layout(LAYOUT_CONTENT); break;
    case IDM_LAYOUT_PICTURE: set_layout(LAYOUT_PICTURE); break;
    case IDM_BULLETS:
        record();
        cur_slide()->bullets = !cur_slide()->bullets;
        slide_changed();
        break;
    case IDM_PICTURE: insert_picture(); break;
    case IDM_NOPICTURE: remove_picture(); break;
    case IDM_BACKGROUND: choose_background(); break;
    case IDM_TEXTCOLOR: choose_text_color(); break;
    case IDM_AUTOCOLOR:
        if (cur_slide()->color != SLIDE_AUTO_COLOR)
        {
            record();
            cur_slide()->color = SLIDE_AUTO_COLOR;
            slide_changed();
        }
        break;
    case IDM_APPLYALL: apply_to_all(); break;
    case IDM_SHOW_START: show_start(0); break;
    case IDM_SHOW_CURRENT: show_start(g_cur); break;
    case IDM_HELP_USE: help_use(); break;
    case IDM_ABOUT: about(); break;
    }
}

static void
init_menu(HMENU menu)
{
    const SLIDE *s = cur_slide();
    HWND edit = focused_edit();
    BOOL canundo = g_nundo || (edit && SendMessageW(edit, EM_CANUNDO, 0, 0));

#define ENABLE(id, on) EnableMenuItem(menu, id, MF_BYCOMMAND | ((on) ? MF_ENABLED : MF_GRAYED))
    ENABLE(IDM_UNDO, canundo);
    ENABLE(IDM_REDO, g_nredo);
    ENABLE(IDM_CUT, edit != NULL);
    ENABLE(IDM_COPY, edit != NULL);
    ENABLE(IDM_PASTE, edit != NULL);
    ENABLE(IDM_SELECTALL, edit != NULL);
    ENABLE(IDM_DELETESLIDE, g_doc.count > 1);
    ENABLE(IDM_MOVEUP, g_cur > 0);
    ENABLE(IDM_MOVEDOWN, g_cur < g_doc.count - 1);
    ENABLE(IDM_PREV, g_cur > 0);
    ENABLE(IDM_NEXT, g_cur < g_doc.count - 1);
    ENABLE(IDM_BULLETS, s->layout == LAYOUT_CONTENT);
    ENABLE(IDM_NOPICTURE, s->picture >= 0);
    ENABLE(IDM_AUTOCOLOR, s->color != SLIDE_AUTO_COLOR);
    ENABLE(IDM_APPLYALL, g_doc.count > 1);
#undef ENABLE
    CheckMenuRadioItem(menu, IDM_LAYOUT_TITLE, IDM_LAYOUT_PICTURE,
                       IDM_LAYOUT_TITLE + (s->layout >= 0 && s->layout < LAYOUT_COUNT ? s->layout : 1),
                       MF_BYCOMMAND);
    CheckMenuItem(menu, IDM_BULLETS, MF_BYCOMMAND | (s->bullets ? MF_CHECKED : MF_UNCHECKED));
}

/* The main window --------------------------------------------------------- */

static void
layout(void)
{
    RECT rc, sb;
    int statush, h, x, w, titleh, texth, ytext, ytitle;

    GetClientRect(g_main, &rc);
    SendMessageW(g_status, WM_SIZE, 0, 0);
    GetWindowRect(g_status, &sb);
    statush = sb.bottom - sb.top;
    h = rc.bottom - statush;
    x = LIST_WIDTH + 4;
    w = rc.right - x - 4;
    if (w < LABEL_WIDTH + 20)
        w = LABEL_WIDTH + 20;
    titleh = g_lineh + 8;
    texth = g_lineh * TEXT_LINES + 8;
    ytext = h - 4 - texth;
    ytitle = ytext - 4 - titleh;
    MoveWindow(g_list, 0, 0, LIST_WIDTH, h > 0 ? h : 0, TRUE);
    MoveWindow(g_preview, x, 0, w + 4, ytitle - 4 > 10 ? ytitle - 4 : 10, TRUE);
    MoveWindow(g_ltitle, x, ytitle + 4, LABEL_WIDTH, g_lineh, TRUE);
    MoveWindow(g_title, x + LABEL_WIDTH, ytitle, w - LABEL_WIDTH, titleh, TRUE);
    MoveWindow(g_ltext, x, ytext + 4, LABEL_WIDTH, g_lineh, TRUE);
    MoveWindow(g_text, x + LABEL_WIDTH, ytext, w - LABEL_WIDTH, texth, TRUE);
}

static HWND
child(DWORD exstyle, const WCHAR *cls, const WCHAR *text, DWORD style, UINT id)
{
    HWND hwnd = CreateWindowExW(exstyle, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
                                g_main, (HMENU)(UINT_PTR)id, g_inst, NULL);
    if (hwnd)
        SendMessageW(hwnd, WM_SETFONT, (WPARAM)g_font, FALSE);
    return hwnd;
}

static LRESULT CALLBACK
MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
        g_main = hwnd;
        g_list = child(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                       LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT | LBS_WANTKEYBOARDINPUT, IDC_LIST);
        g_preview = child(0, PREVIEW_CLASS, L"", 0, IDC_PREVIEW);
        g_ltitle = child(0, L"STATIC", L"Title", SS_LEFT, IDC_LTITLE);
        g_title = child(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_TITLE);
        g_ltext = child(0, L"STATIC", L"Text", SS_LEFT, IDC_LTEXT);
        g_text = child(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
                       ES_AUTOVSCROLL | ES_WANTRETURN, IDC_TEXT);
        g_status = CreateStatusWindowW(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, L"", hwnd,
                                       IDC_STATUS);
        if (!g_list || !g_preview || !g_title || !g_text || !g_status)
            return -1;
        SendMessageW(g_title, EM_LIMITTEXT, MAX_TITLE, 0);
        SendMessageW(g_text, EM_LIMITTEXT, MAX_TEXT, 0);
        g_titleproc = (WNDPROC)SetWindowLongPtrW(g_title, GWLP_WNDPROC, (LONG_PTR)TitleProc);
        g_textproc = (WNDPROC)SetWindowLongPtrW(g_text, GWLP_WNDPROC, (LONG_PTR)TextProc);
        return 0;

    case WM_SIZE:
        layout();
        return 0;

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE)
        {
            HWND f = GetFocus();
            if (f && IsChild(hwnd, f))
                g_lastfocus = f;
        }
        break;

    case WM_SETFOCUS:
        SetFocus(g_lastfocus && IsWindow(g_lastfocus) ? g_lastfocus : g_title);
        return 0;

    case WM_MEASUREITEM:
    {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
        if (mi->CtlID == IDC_LIST)
        {
            mi->itemHeight = ITEM_HEIGHT;
            return TRUE;
        }
        break;
    }

    case WM_DRAWITEM:
        if (((DRAWITEMSTRUCT *)lp)->CtlID == IDC_LIST)
        {
            draw_item((DRAWITEMSTRUCT *)lp);
            return TRUE;
        }
        break;

    case WM_VKEYTOITEM:
        if ((HWND)lp == g_list && LOWORD(wp) == VK_DELETE)
        {
            delete_slide();
            return -2;
        }
        return -1;

    case WM_COMMAND:
        if (!lp)
        {
            command(LOWORD(wp));
            return 0;
        }
        if ((HWND)lp == g_list && HIWORD(wp) == LBN_SELCHANGE)
        {
            int i = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
            if (i >= 0 && i != g_cur)
                select_slide(i);
            return 0;
        }
        if (((HWND)lp == g_title || (HWND)lp == g_text) && HIWORD(wp) == EN_CHANGE)
        {
            edit_changed((HWND)lp);
            return 0;
        }
        break;

    case WM_INITMENUPOPUP:
        init_menu((HMENU)wp);
        return 0;

    case WM_CLOSE:
        if (g_show)
            DestroyWindow(g_show);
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
create_font(void)
{
    NONCLIENTMETRICSW ncm;
    TEXTMETRICW tm;
    HDC hdc;

    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0))
        g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    if (!g_font)
        g_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    hdc = GetDC(NULL);
    SelectObject(hdc, g_font);
    GetTextMetricsW(hdc, &tm);
    ReleaseDC(NULL, hdc);
    g_lineh = tm.tmHeight;
}

/* The program's arguments: [/show] a file to open (and show) */
static BOOL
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
    if (!_wcsnicmp(line, L"/show", 5) && (line[5] == ' ' || line[5] == '\t'))
    {
        g_showonly = TRUE;
        line += 5;
        while (*line == ' ' || *line == '\t')
            line++;
    }
    if (!*line)
        return FALSE;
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
        return FALSE;
    memcpy(path, line, len * sizeof(WCHAR));
    path[len] = 0;
    return load_file(path);
}

int WINAPI
WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nShowCmd)
{
    WNDCLASSEXW wc;
    MSG msg;

    (void)hPrevInstance;
    (void)lpCmdLine;
    g_inst = hInstance;
    InitCommonControls();
    create_font();
    doc_init(&g_doc);
    if (doc_insert(&g_doc, 0, NULL) < 0)
        return 1;
    g_doc.slides[0].layout = LAYOUT_TITLE;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);

    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = PreviewProc;
    wc.lpszClassName = PREVIEW_CLASS;
    if (!RegisterClassExW(&wc))
        return 1;

    wc.style = 0;
    wc.lpfnWndProc = ShowProc;
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = SHOW_CLASS;
    if (!RegisterClassExW(&wc))
        return 1;

    wc.lpfnWndProc = MainProc;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_SLIDES));
    wc.hIconSm = LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_SLIDES), IMAGE_ICON,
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
    refresh_list();
    select_slide(0);
    update_title();
    if (open_argument() && g_showonly)
    {
        /* the show only, its window the program's */
        show_start(0);
        if (!g_show)
            return 1;
    }
    else if (g_showonly)
    {
        return 1;
    }
    else
    {
        ShowWindow(g_main, (nShowCmd == SW_SHOWNORMAL || nShowCmd == SW_SHOWDEFAULT) ?
                           SW_SHOWMAXIMIZED : nShowCmd);
        UpdateWindow(g_main);
        SetFocus(g_title);
    }

    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (g_show && msg.hwnd == g_show)
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }
        if (!TranslateAcceleratorW(g_main, g_accel, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    render_forget();
    doc_free(&g_doc);
    clear_undo();
    return (int)msg.wParam;
}
