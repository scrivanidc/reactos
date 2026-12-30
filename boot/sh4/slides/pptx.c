/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: PowerPoint presentations (.pptx), read and written
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * A .pptx file is a ZIP archive of XML parts (Office Open XML,
 * PresentationML, ECMA-376). The parts are read whole, up to MAX_PART, and
 * scanned by the small XML tokenizer of this file (that of the
 * spreadsheet's xlsx.c).
 *
 * Read: the slides in their order, and of each its title (the title
 * placeholder), its text (the body and subtitle placeholders, then the
 * text boxes and the rows of the tables, the levels of the paragraphs
 * kept), its largest picture (PNG, JPEG or BMP, put in the presentation as
 * an inserted one), its background color (of the slide, else its layout,
 * else its master, the theme's colors resolved) and the color of its text.
 * The layout of a slide comes from its layout's type: a title slide, a
 * picture with a caption, else a title and content; whether its
 * paragraphs have bullets from the bullets they name or inherit.
 * Animations, transitions, notes, shapes, charts and the design of the
 * slides are left out.
 *
 * Written: a presentation of 4:3 slides (10 by 7.5 inches, 640 by 480
 * units of 1.125 points) of a master and three layouts, each slide's
 * boxes where render.c draws them, its text at the size it is drawn
 * (PPTX_FIT), explicit fonts, colors, bullets and spacing, and its picture
 * as it is kept. docProps/app.xml names this program: a presentation it
 * wrote is read back without the note of another program's.
 */

#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#define snprintf _snprintf
#define vsnprintf _vsnprintf
#endif
#include "docio.h"

#define MAX_PART        (8 * 1024 * 1024)   /* uncompressed size of an XML part read */
#define MAX_MEDIA       (64L * 1024 * 1024) /* of a picture taken out of the archive */
#define MAX_PATH_A      260
#define PIECE           65536
#define APP_NAME        "ReactOS Presentation"

/* The slide written: 10 by 7.5 inches */
#define SLIDE_CX        9144000L
#define SLIDE_CY        6858000L

#define NS_A "http://schemas.openxmlformats.org/drawingml/2006/main"
#define NS_R "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
#define NS_P "http://schemas.openxmlformats.org/presentationml/2006/main"
#define NS_PKG_REL "http://schemas.openxmlformats.org/package/2006/relationships"
#define REL_TYPE "http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
#define XML_HEAD "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
#define NS_APR "xmlns:a=\"" NS_A "\" xmlns:r=\"" NS_R "\" xmlns:p=\"" NS_P "\""

/* Text ------------------------------------------------------------------- */

typedef struct WBUF
{
    wchar_t *s;
    size_t len, cap;
    int oom;
} WBUF;

static void
wb_add(WBUF *b, wchar_t ch)
{
    if (b->oom)
        return;
    if (b->len + 2 > b->cap)
    {
        size_t cap = b->cap ? b->cap * 2 : 64;
        wchar_t *grown = realloc(b->s, cap * sizeof(wchar_t));
        if (!grown)
        {
            b->oom = 1;
            return;
        }
        b->s = grown;
        b->cap = cap;
    }
    b->s[b->len++] = ch;
    b->s[b->len] = 0;
}

static void
wb_add_cp(WBUF *b, unsigned long cp)
{
    if (sizeof(wchar_t) == 2 && cp >= 0x10000)
    {
        cp -= 0x10000;
        wb_add(b, (wchar_t)(0xD800 + (cp >> 10)));
        wb_add(b, (wchar_t)(0xDC00 + (cp & 0x3FF)));
    }
    else
    {
        wb_add(b, (wchar_t)cp);
    }
}

static void
wb_add_str(WBUF *b, const wchar_t *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        wb_add(b, s[i]);
}

static void
wb_free(WBUF *b)
{
    free(b->s);
    memset(b, 0, sizeof(*b));
}

static const wchar_t *
wb_str(const WBUF *b)
{
    return b->s ? b->s : L"";
}

/* The next code point of UTF-8 text (U+FFFD for a bad sequence) */
static unsigned long
utf8_next(const unsigned char **pp, const unsigned char *end)
{
    const unsigned char *p = *pp;
    unsigned long cp;
    int len, i;

    if (p[0] < 0x80)
    {
        *pp = p + 1;
        return p[0];
    }
    if ((p[0] & 0xE0) == 0xC0)
    {
        len = 2;
        cp = p[0] & 0x1F;
    }
    else if ((p[0] & 0xF0) == 0xE0)
    {
        len = 3;
        cp = p[0] & 0x0F;
    }
    else if ((p[0] & 0xF8) == 0xF0)
    {
        len = 4;
        cp = p[0] & 0x07;
    }
    else
    {
        *pp = p + 1;
        return 0xFFFD;
    }
    if (end - p < len)
    {
        *pp = end;
        return 0xFFFD;
    }
    for (i = 1; i < len; i++)
    {
        if ((p[i] & 0xC0) != 0x80)
        {
            *pp = p + 1;
            return 0xFFFD;
        }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *pp = p + len;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000))
        return 0xFFFD;
    return cp;
}

static int
put_utf8(char *out, unsigned long cp)
{
    if (cp < 0x80)
    {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800)
    {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000)
    {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* The XML entity at p (&lt; &#65; &#x41;...): its length, 0 if none */
static int
entity(const char *p, const char *end, unsigned long *cp)
{
    const char *q;
    size_t n;

    for (q = p + 1; q < end && q - p < 12 && *q != ';'; q++)
        ;
    if (q >= end || *q != ';')
        return 0;
    n = (size_t)(q - p - 1);
    if (n == 2 && !memcmp(p + 1, "lt", 2))
        *cp = '<';
    else if (n == 2 && !memcmp(p + 1, "gt", 2))
        *cp = '>';
    else if (n == 3 && !memcmp(p + 1, "amp", 3))
        *cp = '&';
    else if (n == 4 && !memcmp(p + 1, "quot", 4))
        *cp = '"';
    else if (n == 4 && !memcmp(p + 1, "apos", 4))
        *cp = '\'';
    else if (n >= 2 && p[1] == '#')
    {
        char digits[12], *stop;
        memcpy(digits, p + 2, n - 1);
        digits[n - 1] = 0;
        if (digits[0] == 'x' || digits[0] == 'X')
            *cp = strtoul(digits + 1, &stop, 16);
        else
            *cp = strtoul(digits, &stop, 10);
        if (*stop || !*cp || *cp > 0x10FFFF || (*cp >= 0xD800 && *cp < 0xE000))
            return 0;
    }
    else
    {
        return 0;
    }
    return (int)(q - p + 1);
}

/* Appends the text of an a:t (UTF-8, with its entities unless CDATA): tabs
   and line ends are spaces (a tab that starts a paragraph is its level
   here), other control characters are left out */
static void
wb_add_xml(WBUF *b, const char *text, const char *end, int entities)
{
    const unsigned char *p = (const unsigned char *)text;
    const unsigned char *e = (const unsigned char *)end;

    while (p < e)
    {
        unsigned long cp;
        int n;
        if (entities && *p == '&' && (n = entity((const char *)p, end, &cp)) > 0)
            p += n;
        else
            cp = utf8_next(&p, e);
        if (cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x0B)
            cp = ' ';
        else if (cp < 0x20)
            continue;
        wb_add_cp(b, cp);
    }
}

/* XML -------------------------------------------------------------------- */

enum { X_EOF, X_OPEN, X_CLOSE, X_TEXT };

typedef struct XML
{
    const char *p, *end;
} XML;

typedef struct XTOK
{
    int type;
    int empty;                  /* X_OPEN of <name/> */
    int cdata;
    const char *name;           /* the local name, its prefix left out */
    size_t nlen;
    const char *attrs, *aend;
    const char *text, *tend;    /* X_TEXT, entities still in it */
} XTOK;

static const char *
find(const char *p, const char *end, const char *what)
{
    size_t n = strlen(what);
    for (; p + n <= end; p++)
    {
        if (!memcmp(p, what, n))
            return p;
    }
    return NULL;
}

static int
is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int
xml_next(XML *x, XTOK *t)
{
    const char *p, *q;

    memset(t, 0, sizeof(*t));
    for (;;)
    {
        p = x->p;
        if (p >= x->end)
            return t->type = X_EOF;
        if (*p != '<')
        {
            for (q = p; q < x->end && *q != '<'; q++)
                ;
            t->text = p;
            t->tend = q;
            x->p = q;
            return t->type = X_TEXT;
        }
        if (x->end - p >= 4 && !memcmp(p, "<!--", 4))
        {
            q = find(p + 4, x->end, "-->");
            x->p = q ? q + 3 : x->end;
            continue;
        }
        if (x->end - p >= 9 && !memcmp(p, "<![CDATA[", 9))
        {
            q = find(p + 9, x->end, "]]>");
            if (!q)
                q = x->end;
            t->text = p + 9;
            t->tend = q;
            t->cdata = 1;
            x->p = q < x->end ? q + 3 : q;
            return t->type = X_TEXT;
        }
        if (x->end - p >= 2 && (p[1] == '?' || p[1] == '!'))
        {
            q = memchr(p, '>', (size_t)(x->end - p));
            x->p = q ? q + 1 : x->end;
            continue;
        }
        {
            int close = x->end - p >= 2 && p[1] == '/';
            const char *n = p + 1 + close, *ne, *colon = NULL;
            char quote = 0;

            for (ne = n; ne < x->end && !is_space(*ne) && *ne != '/' && *ne != '>'; ne++)
            {
                if (*ne == ':')
                    colon = ne;
            }
            for (q = ne; q < x->end; q++)
            {
                if (quote)
                {
                    if (*q == quote)
                        quote = 0;
                }
                else if (*q == '"' || *q == '\'')
                {
                    quote = *q;
                }
                else if (*q == '>')
                {
                    break;
                }
            }
            if (q >= x->end)
            {
                x->p = x->end;
                return t->type = X_EOF;
            }
            t->name = colon ? colon + 1 : n;
            t->nlen = (size_t)(ne - t->name);
            t->attrs = ne;
            t->aend = q;
            if (!close && q > ne && q[-1] == '/')
            {
                t->empty = 1;
                t->aend = q - 1;
            }
            x->p = q + 1;
            return t->type = close ? X_CLOSE : X_OPEN;
        }
    }
}

static int
is(const XTOK *t, const char *name)
{
    size_t n = strlen(name);
    return t->nlen == n && !memcmp(t->name, name, n);
}

/* The value of attribute name (its prefix left out; with prefixed set,
   only one that has a prefix, as r:id beside id), decoded, as UTF-8 in
   out; 0 when the element has none */
static int
attr_value(const XTOK *t, const char *name, int prefixed, char *out, size_t size)
{
    const char *p = t->attrs, *end = t->aend;
    size_t nlen = strlen(name);

    while (p < end)
    {
        const char *an, *ae, *local, *v, *ve, *c;
        char quote;

        while (p < end && is_space(*p))
            p++;
        if (p >= end)
            break;
        an = p;
        while (p < end && *p != '=' && !is_space(*p))
            p++;
        ae = p;
        while (p < end && is_space(*p))
            p++;
        if (p >= end || *p != '=')
            return 0;
        p++;
        while (p < end && is_space(*p))
            p++;
        if (p >= end || (*p != '"' && *p != '\''))
            return 0;
        quote = *p++;
        v = p;
        while (p < end && *p != quote)
            p++;
        ve = p;
        if (p < end)
            p++;

        local = an;
        for (c = an; c < ae; c++)
        {
            if (*c == ':')
                local = c + 1;
        }
        if ((size_t)(ae - local) == nlen && !memcmp(local, name, nlen) &&
            !(ae - an >= 5 && !memcmp(an, "xmlns", 5)) && (!prefixed || local != an))
        {
            size_t o = 0;
            while (v < ve && o + 5 < size)
            {
                unsigned long cp;
                int n;
                if (*v == '&' && (n = entity(v, ve, &cp)) > 0)
                {
                    v += n;
                    o += (size_t)put_utf8(out + o, cp);
                }
                else
                {
                    out[o++] = *v++;
                }
            }
            out[o] = 0;
            return 1;
        }
    }
    return 0;
}

static int
xml_attr(const XTOK *t, const char *name, char *out, size_t size)
{
    return attr_value(t, name, 0, out, size);
}

static long
attr_long(const XTOK *t, const char *name, long def)
{
    char buf[32];
    if (!xml_attr(t, name, buf, sizeof(buf)))
        return def;
    return strtol(buf, NULL, 10);
}

/* The rest of an element whose X_OPEN was read: skipped */
static void
skip_element(XML *x, const XTOK *open)
{
    XTOK t;
    int depth = 1;

    if (open->empty)
        return;
    while (depth > 0 && xml_next(x, &t) != X_EOF)
    {
        if (t.type == X_OPEN && !t.empty)
            depth++;
        else if (t.type == X_CLOSE)
            depth--;
    }
}

/* The archive's parts ---------------------------------------------------- */

enum { PART_OK, PART_MISSING, PART_OOM = -2, PART_BIG = -3, PART_BAD = -1 };

/* A part as text (allocated, 0-terminated), or NULL and *status */
static char *
read_part(unzFile uf, const char *name, size_t *len, int *status)
{
    unz_file_info64 info;
    char *data;
    size_t size, got = 0;
    int n;

    *len = 0;
    if (unzLocateFile(uf, name, 2) != UNZ_OK)
    {
        *status = PART_MISSING;
        return NULL;
    }
    if (unzGetCurrentFileInfo64(uf, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK)
    {
        *status = PART_BAD;
        return NULL;
    }
    if (info.uncompressed_size > MAX_PART)
    {
        *status = PART_BIG;
        return NULL;
    }
    size = (size_t)info.uncompressed_size;
    data = malloc(size + 1);
    if (!data)
    {
        *status = PART_OOM;
        return NULL;
    }
    if (unzOpenCurrentFile(uf) != UNZ_OK)
    {
        free(data);
        *status = PART_BAD;
        return NULL;
    }
    while (got < size)
    {
        n = unzReadCurrentFile(uf, data + got, (unsigned)(size - got));
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    if (unzCloseCurrentFile(uf) != UNZ_OK || got < size)
    {
        free(data);
        *status = PART_BAD;
        return NULL;
    }
    data[got] = 0;
    *len = got;
    *status = PART_OK;
    return data;
}

/* target (a relationship's) from the part base: ppt/presentation.xml and
   slides/slide1.xml make ppt/slides/slide1.xml */
static void
part_path(const char *base, const char *target, char *out, size_t size)
{
    char tmp[2 * MAX_PATH_A], *seg[64], *p, *next;
    int n = 0, i;
    size_t o = 0;

    if (target[0] == '/')
    {
        snprintf(tmp, sizeof(tmp), "%s", target + 1);
    }
    else
    {
        const char *slash = strrchr(base, '/');
        int dirlen = slash ? (int)(slash - base + 1) : 0;
        snprintf(tmp, sizeof(tmp), "%.*s%s", dirlen, base, target);
    }
    tmp[sizeof(tmp) - 1] = 0;
    for (p = tmp; p; p = next)
    {
        next = strchr(p, '/');
        if (next)
            *next++ = 0;
        if (!strcmp(p, ".."))
        {
            if (n)
                n--;
        }
        else if (*p && strcmp(p, ".") && n < 64)
        {
            seg[n++] = p;
        }
    }
    out[0] = 0;
    for (i = 0; i < n; i++)
    {
        size_t l = strlen(seg[i]);
        if (o + l + 2 > size)
            break;
        if (i)
            out[o++] = '/';
        memcpy(out + o, seg[i], l);
        o += l;
        out[o] = 0;
    }
}

/* The relationships part of a part: ppt/slides/_rels/slide1.xml.rels */
static void
rels_path(const char *part, char *out, size_t size)
{
    const char *slash = strrchr(part, '/');
    int dirlen = slash ? (int)(slash - part + 1) : 0;
    snprintf(out, size, "%.*s_rels/%s.rels", dirlen, part, part + dirlen);
    out[size - 1] = 0;
}

static int
ends_with(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && !strcmp(s + a - b, tail);
}

/* The target of the relationship with this id, or else the first of a type
   ending with type_tail, as a part's name from base; 1 if found */
static int
rel_part(const char *rels, size_t len, const char *base, const char *id,
         const char *type_tail, char *out, size_t size)
{
    XML x;
    XTOK t;
    char buf[MAX_PATH_A], target[MAX_PATH_A];

    if (!rels)
        return 0;
    x.p = rels;
    x.end = rels + len;
    while (xml_next(&x, &t) != X_EOF)
    {
        if (t.type != X_OPEN || !is(&t, "Relationship"))
            continue;
        if (id && (!xml_attr(&t, "Id", buf, sizeof(buf)) || strcmp(buf, id)))
            continue;
        if (type_tail && (!xml_attr(&t, "Type", buf, sizeof(buf)) || !ends_with(buf, type_tail)))
            continue;
        if (xml_attr(&t, "TargetMode", buf, sizeof(buf)) && !strcmp(buf, "External"))
            continue;
        if (xml_attr(&t, "Target", target, sizeof(target)))
        {
            part_path(base, target, out, size);
            return 1;
        }
    }
    return 0;
}

/* Colors ----------------------------------------------------------------- */

/* Colors are 0xRRGGBB here; a COLORREF (0x00BBGGRR) has them the other way */
static unsigned long
swap_rb(unsigned long c)
{
    return ((c >> 16) & 0xFF) | (c & 0xFF00) | ((c & 0xFF) << 16);
}

static unsigned
luminance(unsigned long rgb)
{
    return (unsigned)((((rgb >> 16) & 0xFF) * 299 + ((rgb >> 8) & 0xFF) * 587 +
                       (rgb & 0xFF) * 114) / 1000);
}

#define SCHEME_COLORS 12

static const char *const scheme_names[SCHEME_COLORS] = {
    "dk1", "lt1", "dk2", "lt2", "accent1", "accent2", "accent3", "accent4", "accent5",
    "accent6", "hlink", "folHlink"
};

/* Office's colors, for a theme that cannot be read */
static const unsigned long scheme_default[SCHEME_COLORS] = {
    0x000000, 0xFFFFFF, 0x44546A, 0xE7E6E6, 0x4472C4, 0xED7D31, 0xA5A5A5, 0xFFC000,
    0x5B9BD5, 0x70AD47, 0x0563C1, 0x954F72
};

/* The names a slide's colors go by, mapped to the theme's by the master */
static const char *const map_names[4] = { "bg1", "tx1", "bg2", "tx2" };
static const int map_default[4] = { 1, 0, 3, 2 };

typedef struct MASTER
{
    char path[MAX_PATH_A];
    unsigned long scheme[SCHEME_COLORS];
    int map[4];
    int bg;                     /* 0 none, 1 a color, 2 a picture */
    unsigned long bgcolor;
} MASTER;

static int
scheme_index(const MASTER *m, const char *name)
{
    int i;
    for (i = 0; i < 4; i++)
    {
        if (!strcmp(name, map_names[i]))
            return m ? m->map[i] : map_default[i];
    }
    for (i = 0; i < SCHEME_COLORS; i++)
    {
        if (!strcmp(name, scheme_names[i]))
            return i;
    }
    return -1;
}

static unsigned long
parse_hex(const char *s, unsigned long def)
{
    char *end;
    unsigned long v = strtoul(s, &end, 16);
    return (end - s == 6 && !*end) ? v : def;
}

/* A color with its luminance made l * mod + off (HSL), the ratios in
   100000ths */
static unsigned long
color_lum(unsigned long c, long mod, long off)
{
    double r = ((c >> 16) & 0xFF) / 255.0, g = ((c >> 8) & 0xFF) / 255.0, b = (c & 0xFF) / 255.0;
    double mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    double mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double h = 0, s = 0, l = (mx + mn) / 2, q, p, t[3];
    int i;
    unsigned long out = 0;

    if (mx > mn)
    {
        double dd = mx - mn;
        s = l > 0.5 ? dd / (2 - mx - mn) : dd / (mx + mn);
        if (mx == r)
            h = (g - b) / dd + (g < b ? 6 : 0);
        else if (mx == g)
            h = (b - r) / dd + 2;
        else
            h = (r - g) / dd + 4;
        h /= 6;
    }
    l = l * mod / 100000.0 + off / 100000.0;
    if (l < 0)
        l = 0;
    if (l > 1)
        l = 1;
    if (s == 0)
    {
        unsigned v = (unsigned)(l * 255 + 0.5);
        return ((unsigned long)v << 16) | ((unsigned long)v << 8) | v;
    }
    q = l < 0.5 ? l * (1 + s) : l + s - l * s;
    p = 2 * l - q;
    t[0] = h + 1.0 / 3;
    t[1] = h;
    t[2] = h - 1.0 / 3;
    for (i = 0; i < 3; i++)
    {
        double x = t[i], v;
        if (x < 0)
            x += 1;
        if (x > 1)
            x -= 1;
        if (x < 1.0 / 6)
            v = p + (q - p) * 6 * x;
        else if (x < 0.5)
            v = q;
        else if (x < 2.0 / 3)
            v = p + (q - p) * (2.0 / 3 - x) * 6;
        else
            v = p;
        out = (out << 8) | (unsigned)(v * 255 + 0.5);
    }
    return out;
}

/* tint (towards white) or shade (towards black), in 100000ths */
static unsigned long
color_mix(unsigned long c, long v, int tint)
{
    unsigned long out = 0;
    int i;
    if (v < 0)
        v = 0;
    if (v > 100000)
        v = 100000;
    for (i = 16; i >= 0; i -= 8)
    {
        long ch = (long)((c >> i) & 0xFF);
        ch = tint ? ch + (255 - ch) * (100000 - v) / 100000 : ch * v / 100000;
        out |= (unsigned long)ch << i;
    }
    return out;
}

static int
is_color(const XTOK *t)
{
    return is(t, "srgbClr") || is(t, "schemeClr") || is(t, "sysClr") || is(t, "prstClr") ||
           is(t, "scrgbClr") || is(t, "hslClr");
}

/* The color of element t (is_color) with its modifiers, read to its end */
static unsigned long
read_color(XML *x, const XTOK *t, const MASTER *m)
{
    char v[32];
    unsigned long c = 0x808080;
    XTOK u;
    int depth = 1;

    if (is(t, "srgbClr"))
    {
        if (xml_attr(t, "val", v, sizeof(v)))
            c = parse_hex(v, c);
    }
    else if (is(t, "schemeClr"))
    {
        int i = xml_attr(t, "val", v, sizeof(v)) ? scheme_index(m, v) : -1;
        if (i >= 0)
            c = m ? m->scheme[i] : scheme_default[i];
    }
    else if (is(t, "sysClr"))
    {
        if (xml_attr(t, "lastClr", v, sizeof(v)))
            c = parse_hex(v, c);
        else if (xml_attr(t, "val", v, sizeof(v)))
            c = !strcmp(v, "window") ? 0xFFFFFF : 0x000000;
    }
    else if (is(t, "prstClr"))
    {
        if (xml_attr(t, "val", v, sizeof(v)))
            c = !strcmp(v, "white") ? 0xFFFFFF : !strcmp(v, "black") ? 0x000000 :
                !strcmp(v, "red") ? 0xFF0000 : !strcmp(v, "blue") ? 0x0000FF :
                !strcmp(v, "green") ? 0x008000 : !strcmp(v, "yellow") ? 0xFFFF00 : c;
    }
    else if (is(t, "scrgbClr"))
    {
        long r = attr_long(t, "r", 50000), g = attr_long(t, "g", 50000), b = attr_long(t, "b", 50000);
        c = ((unsigned long)(r * 255 / 100000) << 16) | ((unsigned long)(g * 255 / 100000) << 8) |
            (unsigned long)(b * 255 / 100000);
    }
    if (t->empty)
        return c;
    while (depth > 0 && xml_next(x, &u) != X_EOF)
    {
        if (u.type == X_OPEN)
        {
            if (depth == 1)
            {
                if (is(&u, "lumMod"))
                    c = color_lum(c, attr_long(&u, "val", 100000), 0);
                else if (is(&u, "lumOff"))
                    c = color_lum(c, 100000, attr_long(&u, "val", 0));
                else if (is(&u, "tint"))
                    c = color_mix(c, attr_long(&u, "val", 100000), 1);
                else if (is(&u, "shade"))
                    c = color_mix(c, attr_long(&u, "val", 100000), 0);
            }
            if (!u.empty)
                depth++;
        }
        else if (u.type == X_CLOSE)
        {
            depth--;
        }
    }
    return c & 0xFFFFFF;
}

/* A background (p:bg, its X_OPEN read): 1 and its color, 2 for a picture,
   0 for none. A gradient gives its first color. */
static int
read_background(XML *x, const XTOK *open, const MASTER *m, unsigned long *color)
{
    XTOK t;
    int depth = 1, found = 0;

    if (open->empty)
        return 0;
    while (depth > 0 && xml_next(x, &t) != X_EOF)
    {
        if (t.type == X_OPEN)
        {
            if (!found && is(&t, "blipFill"))
            {
                found = 2;
                skip_element(x, &t);
                continue;
            }
            if (!found && is_color(&t))
            {
                *color = read_color(x, &t, m);
                found = 1;
                continue;
            }
            if (!t.empty)
                depth++;
        }
        else if (t.type == X_CLOSE)
        {
            depth--;
        }
    }
    return found;
}

/* Reading ---------------------------------------------------------------- */

enum { LT_OTHER, LT_TITLE, LT_PICTURE };

typedef struct LAYOUTPART
{
    char path[MAX_PATH_A];
    int type;
    int bg;
    unsigned long bgcolor;
    int master;                 /* in LOAD.masters, or -1 */
} LAYOUTPART;

typedef struct MEDIA
{
    char path[MAX_PATH_A];
    int picture;                /* in the presentation, or an error */
} MEDIA;

#define MAX_MASTERS     8
#define MAX_LAYOUTS     48
#define MAX_MEDIA_KEPT  128

typedef struct LOAD
{
    unzFile uf;
    DOC doc;
    int notes, lost;
    long cx, cy;                /* the slide's size, EMU */
    unsigned char *piece;
    MASTER masters[MAX_MASTERS];
    int nmasters;
    LAYOUTPART layouts[MAX_LAYOUTS];
    int nlayouts;
    MEDIA media[MAX_MEDIA_KEPT];
    int nmedia;
} LOAD;

static int
part_error(int status)
{
    return status == PART_OOM ? DOC_NOMEMORY : status == PART_BIG ? DOC_TOOLARGE : DOC_BADFILE;
}

/* A master: its theme's colors, its color map and its background */
static int
get_master(LOAD *ld, const char *path)
{
    MASTER *m;
    char *data, *rels, *theme, rp[MAX_PATH_A], tp[MAX_PATH_A], v[32];
    size_t len, rlen, tlen;
    int status, i, slot;
    XML x;
    XTOK t;

    for (i = 0; i < ld->nmasters; i++)
    {
        if (!strcmp(ld->masters[i].path, path))
            return i;
    }
    slot = ld->nmasters < MAX_MASTERS ? ld->nmasters++ : MAX_MASTERS - 1;
    m = &ld->masters[slot];
    memset(m, 0, sizeof(*m));
    snprintf(m->path, sizeof(m->path), "%s", path);
    m->path[sizeof(m->path) - 1] = 0;
    memcpy(m->scheme, scheme_default, sizeof(m->scheme));
    memcpy(m->map, map_default, sizeof(m->map));

    data = read_part(ld->uf, path, &len, &status);
    if (!data)
        return slot;

    /* the theme */
    rels_path(path, rp, sizeof(rp));
    rels = read_part(ld->uf, rp, &rlen, &status);
    if (rel_part(rels, rlen, path, NULL, "/theme", tp, sizeof(tp)) &&
        (theme = read_part(ld->uf, tp, &tlen, &status)) != NULL)
    {
        int in_scheme = 0, which = -1;
        x.p = theme;
        x.end = theme + tlen;
        while (xml_next(&x, &t) != X_EOF)
        {
            if (t.type == X_OPEN && is(&t, "clrScheme"))
            {
                in_scheme = 1;
            }
            else if (t.type == X_CLOSE && is(&t, "clrScheme"))
            {
                break;
            }
            else if (in_scheme && t.type == X_OPEN)
            {
                if (is_color(&t))
                {
                    unsigned long c = read_color(&x, &t, NULL);
                    if (which >= 0)
                        m->scheme[which] = c;
                    which = -1;
                    continue;
                }
                for (i = 0; i < SCHEME_COLORS; i++)
                {
                    if (is(&t, scheme_names[i]))
                        which = i;
                }
            }
        }
        free(theme);
    }
    free(rels);

    /* the color map (after the background in the part) */
    x.p = data;
    x.end = data + len;
    while (xml_next(&x, &t) != X_EOF)
    {
        if (t.type == X_OPEN && is(&t, "clrMap"))
        {
            for (i = 0; i < 4; i++)
            {
                if (xml_attr(&t, map_names[i], v, sizeof(v)))
                {
                    int k = scheme_index(NULL, v);
                    if (k >= 0)
                        m->map[i] = k;
                }
            }
            break;
        }
    }
    /* the background */
    x.p = data;
    x.end = data + len;
    while (xml_next(&x, &t) != X_EOF)
    {
        if (t.type == X_OPEN && is(&t, "bg"))
        {
            m->bg = read_background(&x, &t, m, &m->bgcolor);
            break;
        }
        if (t.type == X_OPEN && is(&t, "spTree"))
            break;
    }
    free(data);
    return slot;
}

static LAYOUTPART *
get_layout(LOAD *ld, const char *path)
{
    LAYOUTPART *l;
    char *data, *rels, rp[MAX_PATH_A], mp[MAX_PATH_A], v[32];
    size_t len, rlen;
    int status, i, slot;
    XML x;
    XTOK t;

    for (i = 0; i < ld->nlayouts; i++)
    {
        if (!strcmp(ld->layouts[i].path, path))
            return &ld->layouts[i];
    }
    slot = ld->nlayouts < MAX_LAYOUTS ? ld->nlayouts++ : MAX_LAYOUTS - 1;
    l = &ld->layouts[slot];
    memset(l, 0, sizeof(*l));
    snprintf(l->path, sizeof(l->path), "%s", path);
    l->path[sizeof(l->path) - 1] = 0;
    l->master = -1;

    rels_path(path, rp, sizeof(rp));
    rels = read_part(ld->uf, rp, &rlen, &status);
    if (rel_part(rels, rlen, path, NULL, "/slideMaster", mp, sizeof(mp)))
        l->master = get_master(ld, mp);
    free(rels);

    data = read_part(ld->uf, path, &len, &status);
    if (!data)
        return l;
    x.p = data;
    x.end = data + len;
    while (xml_next(&x, &t) != X_EOF)
    {
        if (t.type != X_OPEN)
            continue;
        if (is(&t, "sldLayout"))
        {
            if (xml_attr(&t, "type", v, sizeof(v)))
                l->type = !strcmp(v, "title") ? LT_TITLE : !strcmp(v, "picTx") ? LT_PICTURE : LT_OTHER;
        }
        else if (is(&t, "bg"))
        {
            l->bg = read_background(&x, &t, l->master >= 0 ? &ld->masters[l->master] : NULL,
                                    &l->bgcolor);
            break;
        }
        else if (is(&t, "spTree"))
        {
            break;
        }
    }
    free(data);
    return l;
}

/* A picture of the archive put in the presentation: its index, else an
   error (a kind not read, damaged) */
static int
media_picture(LOAD *ld, const char *path)
{
    unz_file_info64 info;
    wchar_t tmp[MAX_PATH_A];
    FILE *f;
    int i, n, result = DOC_BADPICTURE;
    ZPOS64_T left;

    for (i = 0; i < ld->nmedia; i++)
    {
        if (!strcmp(ld->media[i].path, path))
            return ld->media[i].picture;
    }
    if (unzLocateFile(ld->uf, path, 2) != UNZ_OK ||
        unzGetCurrentFileInfo64(ld->uf, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK)
    {
        return DOC_BADPICTURE;
    }
    if (info.uncompressed_size > (ZPOS64_T)MAX_MEDIA)
        return DOC_TOOLARGE;
    /* taken out to a temporary file: a photo need not be in memory whole */
    f = doc_scratch_file(tmp);
    if (!f)
        return DOC_CANNOTWRITE;
    if (unzOpenCurrentFile(ld->uf) == UNZ_OK)
    {
        left = info.uncompressed_size;
        while (left)
        {
            n = unzReadCurrentFile(ld->uf, ld->piece, PIECE);
            if (n <= 0 || fwrite(ld->piece, 1, (size_t)n, f) != (size_t)n)
                break;
            left -= (ZPOS64_T)n;
        }
        if (unzCloseCurrentFile(ld->uf) == UNZ_OK && !left && !fflush(f) && !fseek(f, 0, SEEK_SET))
            result = doc_add_picture_file(&ld->doc, f);
    }
    fclose(f);
    if (tmp[0])
        doc_remove_path(tmp);
    if (ld->nmedia < MAX_MEDIA_KEPT)
    {
        MEDIA *e = &ld->media[ld->nmedia++];
        snprintf(e->path, sizeof(e->path), "%s", path);
        e->path[sizeof(e->path) - 1] = 0;
        e->picture = result;
    }
    return result;
}

/* What a shape of a slide is */
enum { SH_BOX, SH_TITLE, SH_CTRTITLE, SH_BODY, SH_SKIP, SH_TABLE };

/* What a slide has, while it is read */
typedef struct READING
{
    const MASTER *master;
    /* the shape being read */
    int kind;
    WBUF text;
    int paras, bunone, buchar;
    int has_color;
    unsigned long color;
    int level;
    int rows, cells, cell_start;
    /* the slide */
    WBUF title, body, extra;
    int ctr, body_ph;
    int body_paras, body_bunone, buchar_all;
    int has_title_color, has_body_color;
    unsigned long title_color, body_color;
    char pic[64];
    double pic_area;
    int pics;
    int bg;
    unsigned long bgcolor;
} READING;

static void
append_block(WBUF *to, const WBUF *from)
{
    size_t start = 0, end = from->len;
    /* without its empty paragraphs at the start and the end */
    while (start < end && (from->s[start] == '\n' || from->s[start] == ' '))
        start++;
    while (end > start && (from->s[end - 1] == '\n' || from->s[end - 1] == ' ' ||
                           from->s[end - 1] == '\t'))
    {
        end--;
    }
    if (end <= start)
        return;
    if (to->len)
        wb_add(to, '\n');
    wb_add_str(to, from->s + start, end - start);
}

static void
end_shape(READING *r)
{
    switch (r->kind)
    {
    case SH_TITLE:
    case SH_CTRTITLE:
        if (!r->title.len)
        {
            size_t i;
            append_block(&r->title, &r->text);
            for (i = 0; i < r->title.len; i++)
            {
                if (r->title.s[i] == '\n' || r->title.s[i] == '\t')
                    r->title.s[i] = ' ';
            }
            if (r->kind == SH_CTRTITLE)
                r->ctr = 1;
            if (r->has_color && !r->has_title_color)
            {
                r->has_title_color = 1;
                r->title_color = r->color;
            }
            break;
        }
        /* a second title: text */
        append_block(&r->extra, &r->text);
        break;
    case SH_BODY:
        if (r->text.len)
        {
            append_block(&r->body, &r->text);
            r->body_ph = 1;
            r->body_paras += r->paras;
            r->body_bunone += r->bunone;
        }
        r->buchar_all += r->buchar;
        if (r->has_color && !r->has_body_color && r->text.len)
        {
            r->has_body_color = 1;
            r->body_color = r->color;
        }
        break;
    case SH_BOX:
    case SH_TABLE:
        append_block(&r->extra, &r->text);
        r->buchar_all += r->buchar;
        if (r->has_color && !r->has_body_color && r->text.len)
        {
            r->has_body_color = 1;
            r->body_color = r->color;
        }
        break;
    default:
        break;
    }
    r->kind = SH_SKIP;
    r->text.len = 0;
    if (r->text.s)
        r->text.s[0] = 0;
    r->paras = r->bunone = r->buchar = r->has_color = 0;
}

static int
placeholder_kind(const XTOK *t)
{
    char v[32];
    if (!xml_attr(t, "type", v, sizeof(v)))
        return SH_BODY;
    if (!strcmp(v, "title"))
        return SH_TITLE;
    if (!strcmp(v, "ctrTitle"))
        return SH_CTRTITLE;
    if (!strcmp(v, "dt") || !strcmp(v, "ftr") || !strcmp(v, "sldNum") || !strcmp(v, "hdr") ||
        !strcmp(v, "sldImg"))
    {
        return SH_SKIP;
    }
    return SH_BODY;
}

static void
read_slide_xml(READING *r, const char *data, size_t len)
{
    XML x;
    XTOK t;
    int in_shape = 0, in_txbody = 0, in_ppr = 0, in_rpr = 0, in_fill = 0, in_t = 0;
    int in_pic = 0, in_xfrm = 0, in_tbl = 0, in_tc = 0;
    long pic_cx = 0, pic_cy = 0;
    char embed[64];

    x.p = data;
    x.end = data + len;
    embed[0] = 0;
    r->kind = SH_SKIP;
    while (xml_next(&x, &t) != X_EOF)
    {
        if (t.type == X_TEXT)
        {
            if (in_t && in_shape)
                wb_add_xml(&r->text, t.text, t.tend, !t.cdata);
            continue;
        }
        if (t.type == X_OPEN)
        {
            /* of the choices of newer programs, the one any program reads */
            if (is(&t, "Choice"))
            {
                skip_element(&x, &t);
                continue;
            }
            if (is(&t, "bg") && !in_shape && !in_pic)
            {
                r->bg = read_background(&x, &t, r->master, &r->bgcolor);
                continue;
            }
            if (is(&t, "sp") || is(&t, "graphicFrame"))
            {
                if (in_shape)
                    end_shape(r);
                in_shape = 1;
                r->kind = is(&t, "sp") ? SH_BOX : SH_TABLE;
                r->rows = r->cells = 0;
                if (t.empty)
                {
                    end_shape(r);
                    in_shape = 0;
                }
                continue;
            }
            if (is(&t, "pic"))
            {
                in_pic = !t.empty;
                embed[0] = 0;
                pic_cx = pic_cy = 0;
                continue;
            }
            if (in_pic)
            {
                if (is(&t, "blip"))
                {
                    if (!xml_attr(&t, "embed", embed, sizeof(embed)))
                        embed[0] = 0;
                }
                else if (is(&t, "xfrm"))
                {
                    in_xfrm = !t.empty;
                }
                else if (in_xfrm && is(&t, "ext"))
                {
                    pic_cx = attr_long(&t, "cx", 0);
                    pic_cy = attr_long(&t, "cy", 0);
                }
                continue;
            }
            if (!in_shape)
                continue;
            if (is(&t, "ph"))
            {
                if (r->kind == SH_BOX)
                    r->kind = placeholder_kind(&t);
            }
            else if (is(&t, "txBody"))
            {
                in_txbody = !t.empty;
            }
            else if (is(&t, "tbl"))
            {
                in_tbl = !t.empty;
            }
            else if (in_tbl && is(&t, "tr"))
            {
                if (r->rows++)
                    wb_add(&r->text, '\n');
                r->cells = 0;
            }
            else if (in_tbl && is(&t, "tc"))
            {
                char v[8];
                in_tc = !t.empty;
                if (xml_attr(&t, "hMerge", v, sizeof(v)) || xml_attr(&t, "vMerge", v, sizeof(v)))
                {
                    if (in_tc)
                        skip_element(&x, &t);
                    in_tc = 0;
                    continue;
                }
                if (r->cells++)
                {
                    wb_add(&r->text, ' ');
                    wb_add(&r->text, '|');
                    wb_add(&r->text, ' ');
                }
                r->cell_start = (int)r->text.len;
            }
            else if (is(&t, "p") && (in_txbody || in_tc))
            {
                r->level = 0;
                if (in_tbl)
                {
                    if ((int)r->text.len > r->cell_start)
                        wb_add(&r->text, ' ');
                }
                else if (r->paras++)
                {
                    wb_add(&r->text, '\n');
                }
            }
            else if (is(&t, "pPr"))
            {
                long lvl = attr_long(&t, "lvl", 0), i;
                in_ppr = !t.empty;
                if (!in_tbl && r->kind != SH_TITLE && r->kind != SH_CTRTITLE)
                {
                    if (lvl > MAX_LEVEL)
                        lvl = MAX_LEVEL;
                    for (i = 0; i < lvl; i++)
                        wb_add(&r->text, '\t');
                    r->level = (int)lvl;
                }
            }
            else if (in_ppr && is(&t, "buNone"))
            {
                r->bunone++;
            }
            else if (in_ppr && (is(&t, "buChar") || is(&t, "buAutoNum") || is(&t, "buBlip")))
            {
                r->buchar++;
            }
            else if (is(&t, "rPr") || is(&t, "endParaRPr"))
            {
                in_rpr = !t.empty;
            }
            else if (in_rpr && is(&t, "solidFill"))
            {
                in_fill = !t.empty;
            }
            else if (in_fill && is_color(&t))
            {
                unsigned long c = read_color(&x, &t, r->master);
                if (!r->has_color)
                {
                    r->has_color = 1;
                    r->color = c;
                }
            }
            else if (in_rpr && is(&t, "ln"))
            {
                /* a run's outline, not its color */
                skip_element(&x, &t);
            }
            else if (is(&t, "t"))
            {
                in_t = !t.empty;
            }
            else if (is(&t, "br") && in_txbody)
            {
                if (r->kind == SH_TITLE || r->kind == SH_CTRTITLE || in_tbl)
                {
                    wb_add(&r->text, ' ');
                }
                else
                {
                    int i;
                    wb_add(&r->text, '\n');
                    for (i = 0; i < r->level; i++)
                        wb_add(&r->text, '\t');
                    r->paras++;
                }
            }
            continue;
        }
        if (t.type == X_CLOSE)
        {
            if (is(&t, "pic") && in_pic)
            {
                in_pic = in_xfrm = 0;
                if (embed[0])
                {
                    double area = (double)pic_cx * (double)pic_cy;
                    if (area <= 0)
                        area = 1;
                    r->pics++;
                    if (area > r->pic_area)
                    {
                        r->pic_area = area;
                        memcpy(r->pic, embed, sizeof(r->pic));
                    }
                }
            }
            else if (in_pic && is(&t, "xfrm"))
            {
                in_xfrm = 0;
            }
            else if ((is(&t, "sp") || is(&t, "graphicFrame")) && in_shape)
            {
                end_shape(r);
                in_shape = in_txbody = in_tbl = in_tc = 0;
            }
            else if (is(&t, "txBody"))
            {
                in_txbody = 0;
            }
            else if (is(&t, "tbl"))
            {
                in_tbl = 0;
            }
            else if (is(&t, "tc"))
            {
                in_tc = 0;
            }
            else if (is(&t, "pPr"))
            {
                in_ppr = 0;
            }
            else if (is(&t, "rPr") || is(&t, "endParaRPr"))
            {
                in_rpr = in_fill = 0;
            }
            else if (is(&t, "solidFill"))
            {
                in_fill = 0;
            }
            else if (is(&t, "t"))
            {
                in_t = 0;
            }
        }
    }
    if (in_shape)
        end_shape(r);
}

/* A text color kept unless it is the automatic one, or hard to read on
   the background (one of a background picture, which is not read) */
static unsigned long
slide_color(const READING *r, unsigned long background)
{
    unsigned long c, bg = swap_rb(background);
    unsigned a, b;
    SLIDE probe;

    if (r->has_body_color)
        c = r->body_color;
    else if (r->has_title_color)
        c = r->title_color;
    else
        return SLIDE_AUTO_COLOR;
    a = luminance(c);
    b = luminance(bg);
    if ((a > b ? a - b : b - a) < 60)
        return SLIDE_AUTO_COLOR;
    slide_init(&probe);
    probe.background = background;
    if (slide_text_color(&probe) == swap_rb(c))
        return SLIDE_AUTO_COLOR;
    return swap_rb(c);
}

static int
load_slide(LOAD *ld, const char *path)
{
    READING r;
    SLIDE s;
    LAYOUTPART *layout = NULL;
    const MASTER *master = NULL;
    char *data, *rels, rp[MAX_PATH_A], lp[MAX_PATH_A], mp[MAX_PATH_A];
    size_t len, rlen = 0;
    int status, result = DOC_OK;

    data = read_part(ld->uf, path, &len, &status);
    if (!data)
        return status == PART_OOM ? DOC_NOMEMORY : DOC_OK;
    rels_path(path, rp, sizeof(rp));
    rels = read_part(ld->uf, rp, &rlen, &status);
    if (rel_part(rels, rlen, path, NULL, "/slideLayout", lp, sizeof(lp)))
    {
        layout = get_layout(ld, lp);
        if (layout->master >= 0)
            master = &ld->masters[layout->master];
    }

    memset(&r, 0, sizeof(r));
    r.master = master;
    read_slide_xml(&r, data, len);
    free(data);

    slide_init(&s);
    /* the background: the slide's, else its layout's, else its master's */
    if (r.bg)
        s.background = r.bg == 1 ? swap_rb(r.bgcolor) : 0xFFFFFF;
    else if (layout && layout->bg)
        s.background = layout->bg == 1 ? swap_rb(layout->bgcolor) : 0xFFFFFF;
    else if (master && master->bg)
        s.background = master->bg == 1 ? swap_rb(master->bgcolor) : 0xFFFFFF;

    append_block(&r.body, &r.extra);
    if (r.title.oom || r.body.oom || r.text.oom ||
        slide_set_title(&s, wb_str(&r.title)) || slide_set_text(&s, wb_str(&r.body)))
    {
        result = DOC_NOMEMORY;
    }

    if (result == DOC_OK && r.pic[0] && rel_part(rels, rlen, path, r.pic, NULL, mp, sizeof(mp)))
    {
        int p = media_picture(ld, mp);
        if (p >= 0)
        {
            s.picture = p;
        }
        else if (p == DOC_NOMEMORY)
        {
            result = DOC_NOMEMORY;
        }
        else
        {
            ld->notes |= PPTX_PICTURES_LOST;
            ld->lost++;
        }
    }
    if (r.pics > 1)
        ld->notes |= PPTX_MORE_PICTURES;
    free(rels);

    if ((layout && layout->type == LT_TITLE) || r.ctr)
        s.layout = LAYOUT_TITLE;
    else if (s.picture >= 0 && !s.text &&
             ((layout && layout->type == LT_PICTURE) || !s.title ||
              r.pic_area >= 0.25 * (double)ld->cx * (double)ld->cy))
        s.layout = LAYOUT_PICTURE;
    else
        s.layout = LAYOUT_CONTENT;

    if (r.buchar_all)
        s.bullets = 1;
    else if (r.body_paras && r.body_bunone >= r.body_paras)
        s.bullets = 0;
    else
        s.bullets = r.body_ph;

    s.color = slide_color(&r, s.background);

    if (result == DOC_OK && doc_insert(&ld->doc, ld->doc.count, &s) < 0)
        result = DOC_NOMEMORY;
    slide_free(&s);
    wb_free(&r.text);
    wb_free(&r.title);
    wb_free(&r.body);
    wb_free(&r.extra);
    return result;
}

int
pptx_load(DOC *d, const wchar_t *path, int *notes, int *lost)
{
    LOAD *ld;
    FILE *f;
    zlib_filefunc64_def io;
    char mainpart[MAX_PATH_A], rp[MAX_PATH_A], sp[MAX_PATH_A], id[64];
    char *rels = NULL, *pres = NULL, *prels = NULL, *app;
    size_t rlen = 0, plen = 0, prlen = 0, alen;
    int status, result = DOC_OK;
    XML x;
    XTOK t;

    *notes = 0;
    *lost = 0;
    f = doc_open_path(path, "rb");
    if (!f)
        return DOC_CANNOTOPEN;
    ld = calloc(1, sizeof(*ld));
    if (!ld)
    {
        fclose(f);
        return DOC_NOMEMORY;
    }
    doc_init(&ld->doc);
    ld->cx = SLIDE_CX;
    ld->cy = SLIDE_CY;
    ld->piece = malloc(PIECE);
    doc_io_fill(&io);
    ld->uf = unzOpen2_64(f, &io);
    if (!ld->uf || !ld->piece)
    {
        result = ld->uf ? DOC_NOMEMORY : DOC_BADFILE;
        goto done;
    }

    /* the presentation part, as the package's relationships name it */
    rels = read_part(ld->uf, "_rels/.rels", &rlen, &status);
    if (!rel_part(rels, rlen, "", NULL, "/officeDocument", mainpart, sizeof(mainpart)))
        strcpy(mainpart, "ppt/presentation.xml");
    pres = read_part(ld->uf, mainpart, &plen, &status);
    if (!pres)
    {
        result = status == PART_MISSING ? DOC_BADFILE : part_error(status);
        goto done;
    }
    app = read_part(ld->uf, "docProps/app.xml", &alen, &status);
    if (!app || !find(app, app + alen, "<Application>" APP_NAME "</Application>"))
        ld->notes |= PPTX_FOREIGN;
    free(app);
    rels_path(mainpart, rp, sizeof(rp));
    prels = read_part(ld->uf, rp, &prlen, &status);

    x.p = pres;
    x.end = pres + plen;
    while (xml_next(&x, &t) != X_EOF && result == DOC_OK)
    {
        if (t.type != X_OPEN)
            continue;
        if (is(&t, "sldSz"))
        {
            ld->cx = attr_long(&t, "cx", SLIDE_CX);
            ld->cy = attr_long(&t, "cy", SLIDE_CY);
            if (ld->cx <= 0 || ld->cy <= 0)
            {
                ld->cx = SLIDE_CX;
                ld->cy = SLIDE_CY;
            }
        }
        else if (is(&t, "sldId") && attr_value(&t, "id", 1, id, sizeof(id)))
        {
            if (ld->doc.count >= MAX_SLIDES)
            {
                ld->notes |= PPTX_MORE_SLIDES;
                break;
            }
            if (rel_part(prels, prlen, mainpart, id, NULL, sp, sizeof(sp)))
                result = load_slide(ld, sp);
        }
    }
    if (result == DOC_OK && ld->doc.count == 0 && doc_insert(&ld->doc, 0, NULL) < 0)
        result = DOC_NOMEMORY;

done:
    free(rels);
    free(pres);
    free(prels);
    free(ld->piece);
    if (ld->uf)
        unzClose(ld->uf);
    fclose(f);
    if (result == DOC_OK)
    {
        /* the pictures are all in the temporary file */
        wcsncpy(ld->doc.path, path, 259);
        ld->doc.path[259] = 0;
        doc_free(d);
        *d = ld->doc;
        *notes = ld->notes;
        *lost = ld->lost;
    }
    else
    {
        doc_free(&ld->doc);
    }
    free(ld);
    return result;
}

/* Writing ---------------------------------------------------------------- */

typedef struct XB
{
    char *s;
    size_t len, cap;
    int err;
} XB;

static void
xb_put(XB *b, const char *s, size_t n)
{
    if (b->err)
        return;
    if (b->len + n + 1 > b->cap)
    {
        size_t cap = b->cap ? b->cap : 8192;
        char *p;
        while (cap < b->len + n + 1)
            cap *= 2;
        p = realloc(b->s, cap);
        if (!p)
        {
            b->err = 1;
            return;
        }
        b->s = p;
        b->cap = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

static void
xb_str(XB *b, const char *s)
{
    xb_put(b, s, strlen(s));
}

static void
xb_fmt(XB *b, const char *format, ...)
{
    char line[512];
    va_list ap;
    int n;

    va_start(ap, format);
    n = vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof(line))
    {
        b->err = 1;
        return;
    }
    xb_put(b, line, (size_t)n);
}

/* Text as XML character data: UTF-8, escaped, without the characters XML
   cannot hold */
static void
xb_text(XB *b, const wchar_t *s, size_t n)
{
    size_t i;
    char u[4];

    for (i = 0; i < n; i++)
    {
        unsigned long cp = (unsigned long)s[i];
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp < 0xDC00 && i + 1 < n &&
            (unsigned long)s[i + 1] >= 0xDC00 && (unsigned long)s[i + 1] < 0xE000)
        {
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned long)s[i + 1] - 0xDC00);
            i++;
        }
        else if ((cp >= 0xD800 && cp < 0xE000) || cp == 0xFFFE || cp == 0xFFFF)
        {
            cp = 0xFFFD;
        }
        if (cp == '&')
            xb_str(b, "&amp;");
        else if (cp == '<')
            xb_str(b, "&lt;");
        else if (cp == '>')
            xb_str(b, "&gt;");
        else if (cp == '"')
            xb_str(b, "&quot;");
        else if (cp < 0x20 && cp != '\t')
            continue;
        else
            xb_put(b, u, (size_t)put_utf8(u, cp));
    }
}

/* Units of the slide to EMU (12700 a point, 1.125 points a unit) */
static long
emu(double units)
{
    return (long)(units * 14287.5 + (units < 0 ? -0.5 : 0.5));
}

/* A size in units to hundredths of a point */
static int
centipoints(double units)
{
    return (int)(units * 112.5 + 0.5);
}

static const char *
anchor_name(int valign)
{
    return valign == 2 ? "b" : valign == 1 ? "ctr" : "t";
}

static void
xb_run_props(XB *b, const char *element, int size, int bold, unsigned long rgb)
{
    xb_fmt(b, "<a:%s lang=\"en-US\" sz=\"%d\" b=\"%d\" dirty=\"0\"><a:solidFill>"
              "<a:srgbClr val=\"%06lX\"/></a:solidFill><a:latin typeface=\"Tahoma\"/>"
              "<a:cs typeface=\"Tahoma\"/></a:%s>", element, size, bold, rgb, element);
}

/* The paragraphs of text: sizes by level (levels set) or one size */
static void
xb_paragraphs(XB *b, const wchar_t *text, const int *sizes, int levels, int bullets, int bold,
              int center, int pct, unsigned long rgb)
{
    const wchar_t *p = text;
    int first = 1;

    for (;;)
    {
        const wchar_t *nl = wcschr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : wcslen(p);
        int level = 0, size;
        double px, mar, ind;

        if (levels)
        {
            while (n && *p == '\t')
            {
                p++;
                n--;
                if (level < MAX_LEVEL)
                    level++;
            }
        }
        px = sizes[level] * pct / 100.0;
        size = centipoints(px);
        mar = levels ? level * LEVEL_INDENT : 0;
        ind = 0;
        if (bullets && n)
        {
            ind = px * BULLET_SPACE;
            mar += ind;
        }
        xb_fmt(b, "<a:p><a:pPr marL=\"%ld\" indent=\"%ld\"", emu(mar), -emu(ind));
        if (level)
            xb_fmt(b, " lvl=\"%d\"", level);
        xb_fmt(b, " algn=\"%s\"><a:lnSpc><a:spcPct val=\"100000\"/></a:lnSpc>"
                  "<a:spcBef><a:spcPts val=\"%d\"/></a:spcBef><a:spcAft><a:spcPts val=\"0\"/>"
                  "</a:spcAft>", center ? "ctr" : "l",
               first ? 0 : (int)(centipoints(px) * PARAGRAPH_GAP));
        if (bullets && n)
            xb_str(b, (level & 1) ? "<a:buFont typeface=\"Tahoma\"/><a:buChar char=\"\xE2\x80\x93\"/>"
                                  : "<a:buFont typeface=\"Tahoma\"/><a:buChar char=\"\xE2\x80\xA2\"/>");
        else
            xb_str(b, "<a:buNone/>");
        xb_str(b, "</a:pPr>");
        if (n)
        {
            xb_str(b, "<a:r>");
            xb_run_props(b, "rPr", size, bold, rgb);
            xb_str(b, "<a:t>");
            xb_text(b, p, n);
            xb_str(b, "</a:t></a:r>");
        }
        xb_run_props(b, "endParaRPr", size, bold, rgb);
        xb_str(b, "</a:p>");
        first = 0;
        if (!nl)
            break;
        p = nl + 1;
    }
}

static void
xb_xfrm(XB *b, const SLIDE_BOX *box)
{
    xb_fmt(b, "<a:xfrm><a:off x=\"%ld\" y=\"%ld\"/><a:ext cx=\"%ld\" cy=\"%ld\"/></a:xfrm>",
           emu(box->left), emu(box->top), emu(box->right - box->left),
           emu(box->bottom - box->top));
}

static void
xb_shape_start(XB *b, int id, const char *name, const char *ph, const SLIDE_BOX *box, int valign)
{
    xb_fmt(b, "<p:sp><p:nvSpPr><p:cNvPr id=\"%d\" name=\"%s %d\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/>"
              "</p:cNvSpPr><p:nvPr>%s</p:nvPr></p:nvSpPr><p:spPr>", id, name, id - 1, ph);
    xb_xfrm(b, box);
    xb_fmt(b, "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/></p:spPr>"
              "<p:txBody><a:bodyPr vert=\"horz\" wrap=\"square\" lIns=\"0\" tIns=\"0\" rIns=\"0\" "
              "bIns=\"0\" rtlCol=\"0\" anchor=\"%s\"><a:normAutofit/></a:bodyPr><a:lstStyle/>",
           anchor_name(valign));
}

static void
xb_shape_end(XB *b)
{
    xb_str(b, "</p:txBody></p:sp>");
}

static unsigned long
blend_rgb(unsigned long a, unsigned long b, int pct)
{
    unsigned long out = 0;
    int i;
    for (i = 16; i >= 0; i -= 8)
    {
        unsigned long x = ((a >> i) & 0xFF) * (unsigned long)pct +
                          ((b >> i) & 0xFF) * (unsigned long)(100 - pct);
        out |= (x / 100) << i;
    }
    return out;
}

static const char *
picture_ext(const PICTURE *p)
{
    return p->type == PIC_JPEG ? "jpeg" : "png";
}

static void
write_slide(XB *b, DOC *d, const SLIDE *s, PPTX_FIT fit)
{
    SLIDE_BOXES l;
    unsigned long bg = swap_rb(s->background), fg = swap_rb(slide_text_color(s));
    int id = 2, pct, size;
    const char *title_ph, *text_ph;

    slide_layout(s, &l);
    xb_str(b, XML_HEAD "<p:sld " NS_APR "><p:cSld>");
    xb_fmt(b, "<p:bg><p:bgPr><a:solidFill><a:srgbClr val=\"%06lX\"/></a:solidFill><a:effectLst/>"
              "</p:bgPr></p:bg>", bg);
    xb_str(b, "<p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/>"
              "</p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/>"
              "<a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>");

    /* the picture under the text, as it is drawn */
    if (s->picture >= 0 && s->picture < d->npictures)
    {
        const PICTURE *p = &d->pictures[s->picture];
        int bw = l.picture.right - l.picture.left, bh = l.picture.bottom - l.picture.top, w, h;
        SLIDE_BOX at;
        pic_fit(p->width, p->height, bw, bh, l.grow, &w, &h);
        if (w > 0 && h > 0)
        {
            at.left = l.picture.left + (bw - w) / 2;
            at.top = l.picture.top + (bh - h) / 2;
            at.right = at.left + w;
            at.bottom = at.top + h;
            xb_fmt(b, "<p:pic><p:nvPicPr><p:cNvPr id=\"%d\" name=\"Picture %d\"/><p:cNvPicPr>"
                      "<a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr>"
                      "<p:blipFill><a:blip r:embed=\"rId2\"/><a:stretch><a:fillRect/></a:stretch>"
                      "</p:blipFill><p:spPr>", id, id - 1);
            xb_xfrm(b, &at);
            xb_str(b, "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>");
            id++;
        }
    }

    if (s->layout == LAYOUT_TITLE)
    {
        title_ph = "<p:ph type=\"ctrTitle\"/>";
        text_ph = "<p:ph type=\"subTitle\" idx=\"1\"/>";
    }
    else
    {
        title_ph = "<p:ph type=\"title\"/>";
        text_ph = "<p:ph idx=\"1\"/>";
    }
    if (s->title)
    {
        pct = fit ? fit(s, 0) : 100;
        size = l.title_size;
        xb_shape_start(b, id, "Title", title_ph, &l.title, l.title_valign);
        xb_paragraphs(b, s->title, &size, 0, 0, 1, l.title_center, pct, fg);
        xb_shape_end(b);
        id++;
    }
    if (l.rule)
    {
        xb_fmt(b, "<p:cxnSp><p:nvCxnSpPr><p:cNvPr id=\"%d\" name=\"Rule %d\"/><p:cNvCxnSpPr/>"
                  "<p:nvPr/></p:nvCxnSpPr><p:spPr><a:xfrm><a:off x=\"%ld\" y=\"%ld\"/>"
                  "<a:ext cx=\"%ld\" cy=\"0\"/></a:xfrm><a:prstGeom prst=\"line\"><a:avLst/>"
                  "</a:prstGeom><a:ln w=\"%ld\"><a:solidFill><a:srgbClr val=\"%06lX\"/>"
                  "</a:solidFill></a:ln></p:spPr></p:cxnSp>",
               id, id - 1, emu(l.title.left), emu(RULE_Y + 0.5), emu(l.title.right - l.title.left),
               emu(1), blend_rgb(fg, bg, 45));
        id++;
    }
    if (s->text && l.show_text)
    {
        pct = fit ? fit(s, 1) : 100;
        xb_shape_start(b, id, "Text", text_ph, &l.text, 0);
        xb_paragraphs(b, s->text, l.text_sizes, 1, l.text_bullets, 0, l.text_center, pct, fg);
        xb_shape_end(b);
        id++;
    }
    xb_str(b, "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>");
}

/* The parts that are the same in every presentation written -------------- */

static const char theme_xml[] =
    XML_HEAD
    "<a:theme xmlns:a=\"" NS_A "\" name=\"ReactOS\"><a:themeElements>"
    "<a:clrScheme name=\"ReactOS\">"
    "<a:dk1><a:srgbClr val=\"000000\"/></a:dk1><a:lt1><a:srgbClr val=\"FFFFFF\"/></a:lt1>"
    "<a:dk2><a:srgbClr val=\"1F3864\"/></a:dk2><a:lt2><a:srgbClr val=\"E7E6E6\"/></a:lt2>"
    "<a:accent1><a:srgbClr val=\"4472C4\"/></a:accent1><a:accent2><a:srgbClr val=\"ED7D31\"/></a:accent2>"
    "<a:accent3><a:srgbClr val=\"A5A5A5\"/></a:accent3><a:accent4><a:srgbClr val=\"FFC000\"/></a:accent4>"
    "<a:accent5><a:srgbClr val=\"5B9BD5\"/></a:accent5><a:accent6><a:srgbClr val=\"70AD47\"/></a:accent6>"
    "<a:hlink><a:srgbClr val=\"0563C1\"/></a:hlink><a:folHlink><a:srgbClr val=\"954F72\"/></a:folHlink>"
    "</a:clrScheme>"
    "<a:fontScheme name=\"ReactOS\"><a:majorFont><a:latin typeface=\"Tahoma\"/><a:ea typeface=\"\"/>"
    "<a:cs typeface=\"\"/></a:majorFont><a:minorFont><a:latin typeface=\"Tahoma\"/>"
    "<a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme>"
    "<a:fmtScheme name=\"ReactOS\"><a:fillStyleLst>"
    "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:tint val=\"50000\"/></a:schemeClr></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:shade val=\"80000\"/></a:schemeClr></a:solidFill>"
    "</a:fillStyleLst><a:lnStyleLst>"
    "<a:ln w=\"6350\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>"
    "<a:ln w=\"12700\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>"
    "<a:ln w=\"19050\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>"
    "</a:lnStyleLst><a:effectStyleLst>"
    "<a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst/></a:effectStyle>"
    "<a:effectStyle><a:effectLst/></a:effectStyle></a:effectStyleLst><a:bgFillStyleLst>"
    "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:tint val=\"50000\"/></a:schemeClr></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:shade val=\"80000\"/></a:schemeClr></a:solidFill>"
    "</a:bgFillStyleLst></a:fmtScheme></a:themeElements><a:objectDefaults/>"
    "<a:extraClrSchemeLst/></a:theme>";

static const char rels_xml[] =
    XML_HEAD
    "<Relationships xmlns=\"" NS_PKG_REL "\">"
    "<Relationship Id=\"rId1\" Type=\"" REL_TYPE "officeDocument\" Target=\"ppt/presentation.xml\"/>"
    "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/"
    "metadata/core-properties\" Target=\"docProps/core.xml\"/>"
    "<Relationship Id=\"rId3\" Type=\"" REL_TYPE "extended-properties\" Target=\"docProps/app.xml\"/>"
    "</Relationships>";

static const char master_rels_xml[] =
    XML_HEAD
    "<Relationships xmlns=\"" NS_PKG_REL "\">"
    "<Relationship Id=\"rId1\" Type=\"" REL_TYPE "slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>"
    "<Relationship Id=\"rId2\" Type=\"" REL_TYPE "slideLayout\" Target=\"../slideLayouts/slideLayout2.xml\"/>"
    "<Relationship Id=\"rId3\" Type=\"" REL_TYPE "slideLayout\" Target=\"../slideLayouts/slideLayout3.xml\"/>"
    "<Relationship Id=\"rId4\" Type=\"" REL_TYPE "theme\" Target=\"../theme/theme1.xml\"/>"
    "</Relationships>";

static const char layout_rels_xml[] =
    XML_HEAD
    "<Relationships xmlns=\"" NS_PKG_REL "\">"
    "<Relationship Id=\"rId1\" Type=\"" REL_TYPE "slideMaster\" Target=\"../slideMasters/slideMaster1.xml\"/>"
    "</Relationships>";

static const char pres_props_xml[] =
    XML_HEAD "<p:presentationPr " NS_APR "/>";

static const char view_props_xml[] =
    XML_HEAD "<p:viewPr " NS_APR "><p:normalViewPr><p:restoredLeft sz=\"15620\"/>"
    "<p:restoredTop sz=\"94660\"/></p:normalViewPr><p:gridSpacing cx=\"76200\" cy=\"76200\"/>"
    "</p:viewPr>";

static const char table_styles_xml[] =
    XML_HEAD "<a:tblStyleLst xmlns:a=\"" NS_A "\" def=\"{5C22544A-7EE6-4342-B048-85BDC9FD1C3A}\"/>";

static const char group_xml[] =
    "<p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
    "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/>"
    "<a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>";

/* A placeholder of a layout or the master, with the text that prompts */
static void
xb_placeholder(XB *b, int id, const char *name, const char *ph, const SLIDE_BOX *box, int valign,
               const char *prompt)
{
    xb_fmt(b, "<p:sp><p:nvSpPr><p:cNvPr id=\"%d\" name=\"%s\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/>"
              "</p:cNvSpPr><p:nvPr>%s</p:nvPr></p:nvSpPr><p:spPr>", id, name, ph);
    xb_xfrm(b, box);
    xb_fmt(b, "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr><p:txBody>"
              "<a:bodyPr vert=\"horz\" wrap=\"square\" lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" "
              "rtlCol=\"0\" anchor=\"%s\"><a:normAutofit/></a:bodyPr><a:lstStyle/><a:p><a:r>"
              "<a:rPr lang=\"en-US\"/><a:t>%s</a:t></a:r></a:p></p:txBody></p:sp>",
           anchor_name(valign), prompt);
}

/* A slide of a layout, for the boxes of slide_layout */
static void
sample_slide(SLIDE *s, int layout, int title)
{
    static wchar_t text[] = L"T";
    slide_init(s);
    s->layout = layout;
    s->title = title ? text : NULL;
}

static void
xb_text_styles(XB *b)
{
    static const int sizes[MAX_LEVEL + 1] = { 26, 22, 20, 18, 16 };
    int i;

    xb_fmt(b, "<p:txStyles><p:titleStyle><a:lvl1pPr algn=\"l\" rtl=\"0\" eaLnBrk=\"1\" "
              "latinLnBrk=\"0\" hangingPunct=\"1\"><a:lnSpc><a:spcPct val=\"100000\"/></a:lnSpc>"
              "<a:spcBef><a:spcPct val=\"0\"/></a:spcBef><a:buNone/><a:defRPr sz=\"%d\" b=\"1\" "
              "kern=\"1200\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill>"
              "<a:latin typeface=\"+mj-lt\"/><a:ea typeface=\"+mj-ea\"/><a:cs typeface=\"+mj-cs\"/>"
              "</a:defRPr></a:lvl1pPr></p:titleStyle><p:bodyStyle>", centipoints(34));
    for (i = 0; i <= MAX_LEVEL; i++)
    {
        double ind = sizes[i] * BULLET_SPACE;
        xb_fmt(b, "<a:lvl%dpPr marL=\"%ld\" indent=\"%ld\" algn=\"l\" rtl=\"0\" eaLnBrk=\"1\" "
                  "latinLnBrk=\"0\" hangingPunct=\"1\"><a:lnSpc><a:spcPct val=\"100000\"/></a:lnSpc>"
                  "<a:spcBef><a:spcPts val=\"%d\"/></a:spcBef><a:buFont typeface=\"Tahoma\"/>"
                  "<a:buChar char=\"%s\"/><a:defRPr sz=\"%d\" kern=\"1200\"><a:solidFill>"
                  "<a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/>"
                  "<a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/></a:defRPr></a:lvl%dpPr>",
               i + 1, emu(i * LEVEL_INDENT + ind), -emu(ind),
               (int)(centipoints(sizes[i]) * PARAGRAPH_GAP),
               (i & 1) ? "\xE2\x80\x93" : "\xE2\x80\xA2", centipoints(sizes[i]), i + 1);
    }
    xb_fmt(b, "</p:bodyStyle><p:otherStyle><a:defPPr><a:defRPr lang=\"en-US\"/></a:defPPr>"
              "<a:lvl1pPr marL=\"0\" algn=\"l\" rtl=\"0\" eaLnBrk=\"1\" latinLnBrk=\"0\" "
              "hangingPunct=\"1\"><a:defRPr sz=\"%d\" kern=\"1200\"><a:solidFill>"
              "<a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/>"
              "<a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/></a:defRPr></a:lvl1pPr>"
              "</p:otherStyle></p:txStyles>", centipoints(20));
}

static void
xb_master(XB *b)
{
    SLIDE s;
    SLIDE_BOXES l;

    sample_slide(&s, LAYOUT_CONTENT, 1);
    slide_layout(&s, &l);
    xb_str(b, XML_HEAD "<p:sldMaster " NS_APR "><p:cSld><p:bg><p:bgRef idx=\"1001\">"
              "<a:schemeClr val=\"bg1\"/></p:bgRef></p:bg>");
    xb_str(b, group_xml);
    xb_placeholder(b, 2, "Title Placeholder 1", "<p:ph type=\"title\"/>", &l.title, l.title_valign,
                   "Title");
    xb_placeholder(b, 3, "Text Placeholder 2", "<p:ph type=\"body\" idx=\"1\"/>", &l.text, 0, "Text");
    xb_str(b, "</p:spTree></p:cSld><p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" "
              "accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" "
              "accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
              "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/>"
              "<p:sldLayoutId id=\"2147483650\" r:id=\"rId2\"/>"
              "<p:sldLayoutId id=\"2147483651\" r:id=\"rId3\"/></p:sldLayoutIdLst>");
    xb_text_styles(b);
    xb_str(b, "</p:sldMaster>");
}

/* The layouts: 1 title, 2 title and content, 3 picture (with a caption) */
static void
xb_layout(XB *b, int which)
{
    static const char *const types[3] = { "title", "obj", "picTx" };
    static const char *const names[3] = { "Title Slide", "Title and Content", "Picture" };
    static const int layouts[3] = { LAYOUT_TITLE, LAYOUT_CONTENT, LAYOUT_PICTURE };
    SLIDE s;
    SLIDE_BOXES l;

    sample_slide(&s, layouts[which], 1);
    slide_layout(&s, &l);
    xb_fmt(b, XML_HEAD "<p:sldLayout " NS_APR " type=\"%s\" preserve=\"1\"><p:cSld name=\"%s\">",
           types[which], names[which]);
    xb_str(b, group_xml);
    if (which == 0)
    {
        xb_placeholder(b, 2, "Title 1", "<p:ph type=\"ctrTitle\"/>", &l.title, l.title_valign, "Title");
        xb_placeholder(b, 3, "Subtitle 2", "<p:ph type=\"subTitle\" idx=\"1\"/>", &l.text, 0,
                       "Subtitle");
    }
    else if (which == 1)
    {
        xb_placeholder(b, 2, "Title 1", "<p:ph type=\"title\"/>", &l.title, l.title_valign, "Title");
        xb_placeholder(b, 3, "Content Placeholder 2", "<p:ph idx=\"1\"/>", &l.text, 0, "Text");
    }
    else
    {
        xb_placeholder(b, 2, "Title 1", "<p:ph type=\"title\"/>", &l.title, l.title_valign, "Caption");
    }
    xb_str(b, "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>");
}

static int
write_xb(zipFile zf, const char *name, XB *b)
{
    int r = b->err ? DOC_NOMEMORY :
            doc_write_entry(zf, name, b->s, b->len, 1) ? DOC_CANNOTWRITE : DOC_OK;
    b->len = 0;
    if (b->s)
        b->s[0] = 0;
    return r;
}

static int
write_static(zipFile zf, const char *name, const char *text)
{
    return doc_write_entry(zf, name, text, strlen(text), 1) ? DOC_CANNOTWRITE : DOC_OK;
}

int
pptx_save(DOC *d, const wchar_t *path, PPTX_FIT fit)
{
    wchar_t tmp[270];
    char name[64], when[32];
    char *used;
    XB b;
    FILE *f;
    zipFile zf;
    zlib_filefunc64_def io;
    int i, result = DOC_OK;
    time_t now = time(NULL);
    struct tm *tm = gmtime(&now);

    if (wcslen(path) + 5 > 259)
        return DOC_CANNOTWRITE;
    used = calloc(d->npictures + 1, 1);
    if (!used)
        return DOC_NOMEMORY;
    for (i = 0; i < d->count; i++)
    {
        int p = d->slides[i].picture;
        if (p >= 0 && p < d->npictures)
            used[p] = 1;
    }
    if (tm)
        strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", tm);
    else
        strcpy(when, "2026-01-01T00:00:00Z");

    wcscpy(tmp, path);
    wcscat(tmp, L".tmp");
    f = doc_open_path(tmp, "wb");
    if (!f)
    {
        free(used);
        return DOC_CANNOTWRITE;
    }
    memset(&b, 0, sizeof(b));
    doc_io_fill(&io);
    zf = zipOpen2_64(f, APPEND_STATUS_CREATE, NULL, &io);
    if (!zf)
        result = DOC_CANNOTWRITE;

    /* the package */
    if (result == DOC_OK)
    {
        xb_str(&b, XML_HEAD "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/"
                   "content-types\"><Default Extension=\"rels\" ContentType=\"application/"
                   "vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" "
                   "ContentType=\"application/xml\"/><Default Extension=\"png\" ContentType=\""
                   "image/png\"/><Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>"
                   "<Override PartName=\"/ppt/presentation.xml\" ContentType=\"application/"
                   "vnd.openxmlformats-officedocument.presentationml.presentation.main+xml\"/>"
                   "<Override PartName=\"/ppt/slideMasters/slideMaster1.xml\" ContentType=\""
                   "application/vnd.openxmlformats-officedocument.presentationml.slideMaster+xml\"/>");
        for (i = 1; i <= 3; i++)
            xb_fmt(&b, "<Override PartName=\"/ppt/slideLayouts/slideLayout%d.xml\" ContentType=\""
                       "application/vnd.openxmlformats-officedocument.presentationml.slideLayout+xml\"/>",
                   i);
        xb_str(&b, "<Override PartName=\"/ppt/theme/theme1.xml\" ContentType=\"application/"
                   "vnd.openxmlformats-officedocument.theme+xml\"/>"
                   "<Override PartName=\"/ppt/presProps.xml\" ContentType=\"application/"
                   "vnd.openxmlformats-officedocument.presentationml.presProps+xml\"/>"
                   "<Override PartName=\"/ppt/viewProps.xml\" ContentType=\"application/"
                   "vnd.openxmlformats-officedocument.presentationml.viewProps+xml\"/>"
                   "<Override PartName=\"/ppt/tableStyles.xml\" ContentType=\"application/"
                   "vnd.openxmlformats-officedocument.presentationml.tableStyles+xml\"/>"
                   "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/"
                   "vnd.openxmlformats-package.core-properties+xml\"/>"
                   "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/"
                   "vnd.openxmlformats-officedocument.extended-properties+xml\"/>");
        for (i = 1; i <= d->count; i++)
            xb_fmt(&b, "<Override PartName=\"/ppt/slides/slide%d.xml\" ContentType=\"application/"
                       "vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>", i);
        xb_str(&b, "</Types>");
        result = write_xb(zf, "[Content_Types].xml", &b);
    }
    if (result == DOC_OK)
        result = write_static(zf, "_rels/.rels", rels_xml);
    if (result == DOC_OK)
    {
        xb_fmt(&b, XML_HEAD "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/"
                   "package/2006/metadata/core-properties\" xmlns:dc=\"http://purl.org/dc/"
                   "elements/1.1/\" xmlns:dcterms=\"http://purl.org/dc/terms/\" "
                   "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">");
        if (d->count && d->slides[0].title)
        {
            xb_str(&b, "<dc:title>");
            xb_text(&b, d->slides[0].title, wcslen(d->slides[0].title));
            xb_str(&b, "</dc:title>");
        }
        xb_fmt(&b, "<dcterms:created xsi:type=\"dcterms:W3CDTF\">%s</dcterms:created>"
                   "<dcterms:modified xsi:type=\"dcterms:W3CDTF\">%s</dcterms:modified>"
                   "</cp:coreProperties>", when, when);
        result = write_xb(zf, "docProps/core.xml", &b);
    }
    if (result == DOC_OK)
    {
        xb_fmt(&b, XML_HEAD "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/"
                   "2006/extended-properties\" xmlns:vt=\"http://schemas.openxmlformats.org/"
                   "officeDocument/2006/docPropsVTypes\"><Application>" APP_NAME "</Application>"
                   "<Slides>%d</Slides></Properties>", d->count);
        result = write_xb(zf, "docProps/app.xml", &b);
    }

    /* the presentation */
    if (result == DOC_OK)
    {
        xb_str(&b, XML_HEAD "<p:presentation " NS_APR " saveSubsetFonts=\"1\">"
                   "<p:sldMasterIdLst><p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/>"
                   "</p:sldMasterIdLst><p:sldIdLst>");
        for (i = 0; i < d->count; i++)
            xb_fmt(&b, "<p:sldId id=\"%d\" r:id=\"rId%d\"/>", 256 + i, 10 + i);
        xb_fmt(&b, "</p:sldIdLst><p:sldSz cx=\"%ld\" cy=\"%ld\" type=\"screen4x3\"/>"
                   "<p:notesSz cx=\"%ld\" cy=\"%ld\"/></p:presentation>",
               SLIDE_CX, SLIDE_CY, SLIDE_CY, SLIDE_CX);
        result = write_xb(zf, "ppt/presentation.xml", &b);
    }
    if (result == DOC_OK)
    {
        xb_str(&b, XML_HEAD "<Relationships xmlns=\"" NS_PKG_REL "\">"
                   "<Relationship Id=\"rId1\" Type=\"" REL_TYPE "slideMaster\" "
                   "Target=\"slideMasters/slideMaster1.xml\"/>"
                   "<Relationship Id=\"rId2\" Type=\"" REL_TYPE "theme\" Target=\"theme/theme1.xml\"/>"
                   "<Relationship Id=\"rId3\" Type=\"" REL_TYPE "presProps\" Target=\"presProps.xml\"/>"
                   "<Relationship Id=\"rId4\" Type=\"" REL_TYPE "viewProps\" Target=\"viewProps.xml\"/>"
                   "<Relationship Id=\"rId5\" Type=\"" REL_TYPE "tableStyles\" "
                   "Target=\"tableStyles.xml\"/>");
        for (i = 0; i < d->count; i++)
            xb_fmt(&b, "<Relationship Id=\"rId%d\" Type=\"" REL_TYPE "slide\" "
                       "Target=\"slides/slide%d.xml\"/>", 10 + i, i + 1);
        xb_str(&b, "</Relationships>");
        result = write_xb(zf, "ppt/_rels/presentation.xml.rels", &b);
    }
    if (result == DOC_OK)
        result = write_static(zf, "ppt/presProps.xml", pres_props_xml);
    if (result == DOC_OK)
        result = write_static(zf, "ppt/viewProps.xml", view_props_xml);
    if (result == DOC_OK)
        result = write_static(zf, "ppt/tableStyles.xml", table_styles_xml);
    if (result == DOC_OK)
        result = write_static(zf, "ppt/theme/theme1.xml", theme_xml);
    if (result == DOC_OK)
    {
        xb_master(&b);
        result = write_xb(zf, "ppt/slideMasters/slideMaster1.xml", &b);
    }
    if (result == DOC_OK)
        result = write_static(zf, "ppt/slideMasters/_rels/slideMaster1.xml.rels", master_rels_xml);
    for (i = 0; i < 3 && result == DOC_OK; i++)
    {
        xb_layout(&b, i);
        snprintf(name, sizeof(name), "ppt/slideLayouts/slideLayout%d.xml", i + 1);
        result = write_xb(zf, name, &b);
        if (result == DOC_OK)
        {
            snprintf(name, sizeof(name), "ppt/slideLayouts/_rels/slideLayout%d.xml.rels", i + 1);
            result = write_static(zf, name, layout_rels_xml);
        }
    }

    /* the slides */
    for (i = 0; i < d->count && result == DOC_OK; i++)
    {
        const SLIDE *s = &d->slides[i];
        write_slide(&b, d, s, fit);
        snprintf(name, sizeof(name), "ppt/slides/slide%d.xml", i + 1);
        result = write_xb(zf, name, &b);
        if (result != DOC_OK)
            break;
        xb_fmt(&b, XML_HEAD "<Relationships xmlns=\"" NS_PKG_REL "\"><Relationship Id=\"rId1\" "
                   "Type=\"" REL_TYPE "slideLayout\" Target=\"../slideLayouts/slideLayout%d.xml\"/>",
               s->layout == LAYOUT_TITLE ? 1 : s->layout == LAYOUT_PICTURE ? 3 : 2);
        if (s->picture >= 0 && s->picture < d->npictures)
            xb_fmt(&b, "<Relationship Id=\"rId2\" Type=\"" REL_TYPE "image\" "
                       "Target=\"../media/image%d.%s\"/>", s->picture + 1,
                   picture_ext(&d->pictures[s->picture]));
        xb_str(&b, "</Relationships>");
        snprintf(name, sizeof(name), "ppt/slides/_rels/slide%d.xml.rels", i + 1);
        result = write_xb(zf, name, &b);
    }

    /* the pictures, as they are kept */
    for (i = 0; i < d->npictures && result == DOC_OK; i++)
    {
        unsigned char *data;
        size_t length;
        int r;
        if (!used[i])
            continue;
        r = doc_picture_data(d, i, &data, &length);
        if (r != DOC_OK)
        {
            result = r == DOC_NOMEMORY ? r : DOC_BADFILE;
            break;
        }
        snprintf(name, sizeof(name), "ppt/media/image%d.%s", i + 1, picture_ext(&d->pictures[i]));
        if (doc_write_entry(zf, name, data, length, 0))
            result = DOC_CANNOTWRITE;
        free(data);
    }

    if (zf && zipClose(zf, NULL) != ZIP_OK && result == DOC_OK)
        result = DOC_CANNOTWRITE;
    if (fclose(f) && result == DOC_OK)
        result = DOC_CANNOTWRITE;
    free(b.s);
    free(used);
    if (result == DOC_OK && doc_replace_path(tmp, path))
        result = DOC_CANNOTWRITE;
    if (result != DOC_OK)
        doc_remove_path(tmp);
    return result;
}
