/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Spreadsheet: Excel workbooks (.xlsx), read and written
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * An .xlsx file is a ZIP archive of XML parts (Office Open XML,
 * ECMA-376). minizip reads and writes the archive, through the FILE the
 * caller opened (io_* below); the parts are read whole, up to MAX_PART,
 * and scanned by the small XML tokenizer of this file.
 *
 * Read: the first worksheet of the workbook (found through the
 * relationships, as a spreadsheet program does), its shared strings, and
 * of its styles the bold and italic of the font, the horizontal alignment
 * and the number format, reduced to decimals and percent. A formula is
 * kept when calc.c knows all of it; one that names another sheet, a whole
 * column or a function calc.c lacks becomes the value Excel saved with it.
 * Shared formulas are shifted from their first cell.
 *
 * Written: a workbook of one worksheet, its strings inline, a style for
 * each format in use, the cached value of each formula, and the workbook
 * marked to be recalculated when opened.
 */

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "unzip.h"
#include "zip.h"
#include "sheet.h"

#ifdef _WIN32
#define snprintf _snprintf
#endif

#define MAX_PART    (8 * 1024 * 1024)   /* uncompressed size of a part read */
#define FLUSH_SIZE  32768               /* written to the archive in pieces */
#define MAX_PATH_A  260

/* The default column: 64 pixels in Excel (8.43 characters of 7 pixels and
   5 of padding), SHEET_DEFAULT_WIDTH here */
#define EXCEL_DEFAULT_PX 64.0

/* The archive through a FILE ------------------------------------------- */

/* The "file name" given to minizip is the FILE itself */
static voidpf ZCALLBACK
io_open(voidpf opaque, const void *name, int mode)
{
    (void)opaque;
    (void)mode;
    return (voidpf)name;
}

static uLong ZCALLBACK
io_read(voidpf opaque, voidpf stream, void *buf, uLong size)
{
    (void)opaque;
    return (uLong)fread(buf, 1, size, (FILE *)stream);
}

static uLong ZCALLBACK
io_write(voidpf opaque, voidpf stream, const void *buf, uLong size)
{
    (void)opaque;
    return (uLong)fwrite(buf, 1, size, (FILE *)stream);
}

static ZPOS64_T ZCALLBACK
io_tell(voidpf opaque, voidpf stream)
{
    long pos = ftell((FILE *)stream);
    (void)opaque;
    return pos < 0 ? (ZPOS64_T)-1 : (ZPOS64_T)pos;
}

static long ZCALLBACK
io_seek(voidpf opaque, voidpf stream, ZPOS64_T offset, int origin)
{
    int whence = origin == ZLIB_FILEFUNC_SEEK_CUR ? SEEK_CUR :
                 origin == ZLIB_FILEFUNC_SEEK_END ? SEEK_END : SEEK_SET;
    (void)opaque;
    return fseek((FILE *)stream, (long)offset, whence) ? -1 : 0;
}

/* The caller closes the FILE */
static int ZCALLBACK
io_close(voidpf opaque, voidpf stream)
{
    (void)opaque;
    (void)stream;
    return 0;
}

static int ZCALLBACK
io_error(voidpf opaque, voidpf stream)
{
    (void)opaque;
    return ferror((FILE *)stream);
}

static void
io_fill(zlib_filefunc64_def *io)
{
    memset(io, 0, sizeof(*io));
    io->zopen64_file = io_open;
    io->zread_file = io_read;
    io->zwrite_file = io_write;
    io->ztell64_file = io_tell;
    io->zseek64_file = io_seek;
    io->zclose_file = io_close;
    io->zerror_file = io_error;
}

/* Text ------------------------------------------------------------------- */

typedef struct WBUF
{
    wchar_t *s;
    size_t len, cap;
    int oom;
} WBUF;

static void
wb_reset(WBUF *b)
{
    b->len = 0;
    if (b->s)
        b->s[0] = 0;
}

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

/* Appends XML text (UTF-8, with its entities unless CDATA) */
static void
wb_add_xml(WBUF *b, const char *text, const char *end, int entities)
{
    const unsigned char *p = (const unsigned char *)text;
    const unsigned char *e = (const unsigned char *)end;

    while (p < e)
    {
        unsigned long cp;
        int n;
        if (entities && *p == '&' &&
            (n = entity((const char *)p, end, &cp)) > 0)
        {
            p += n;
        }
        else if (*p == '\r')
        {
            /* XML line ends: CR LF and CR are LF */
            p++;
            if (p < e && *p == '\n')
                continue;
            cp = '\n';
        }
        else
        {
            cp = utf8_next(&p, e);
        }
        wb_add_cp(b, cp);
    }
}

static int
hex_digit(wchar_t c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

/* The _xHHHH_ escapes of OOXML strings (_x000D_ a carriage return) */
static void
ooxml_unescape(wchar_t *s)
{
    wchar_t *src, *dst;
    if (!s)
        return;
    for (src = dst = s; *src; )
    {
        if (src[0] == '_' && src[1] == 'x' && hex_digit(src[2]) >= 0 &&
            hex_digit(src[3]) >= 0 && hex_digit(src[4]) >= 0 &&
            hex_digit(src[5]) >= 0 && src[6] == '_')
        {
            *dst++ = (wchar_t)((hex_digit(src[2]) << 12) | (hex_digit(src[3]) << 8) |
                               (hex_digit(src[4]) << 4) | hex_digit(src[5]));
            src += 7;
        }
        else
        {
            *dst++ = *src++;
        }
    }
    *dst = 0;
}

static int
ascii_ieq(const wchar_t *a, const wchar_t *b)
{
    for (; *a && *b; a++, b++)
    {
        wchar_t x = *a, y = *b;
        if (x >= 'a' && x <= 'z')
            x = (wchar_t)(x - 32);
        if (y >= 'a' && y <= 'z')
            y = (wchar_t)(y - 32);
        if (x != y)
            return 0;
    }
    return !*a && !*b;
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

/* The value of attribute name (its prefix left out), decoded, as UTF-8 in
   out; 0 when the element has none */
static int
xml_attr(const XTOK *t, const char *name, char *out, size_t size)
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
            !(ae - an >= 5 && !memcmp(an, "xmlns", 5)))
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

static long
attr_long(const XTOK *t, const char *name, long def)
{
    char buf[32];
    if (!xml_attr(t, name, buf, sizeof(buf)))
        return def;
    return strtol(buf, NULL, 10);
}

/* An attribute of on/off: absent, "1" or "true" is on */
static int
attr_on(const XTOK *t, const char *name)
{
    char buf[16];
    if (!xml_attr(t, name, buf, sizeof(buf)))
        return 1;
    return !strcmp(buf, "1") || !strcmp(buf, "true");
}

/* A cell reference (A1, $B$2): 0-based, without a limit; 1 if it is one */
static int
parse_cellref(const char *s, int *r, int *c)
{
    long col = 0, row = 0;
    int letters = 0, digits = 0;

    if (*s == '$')
        s++;
    for (; (*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z'); s++)
    {
        col = col * 26 + ((*s | 0x20) - 'a' + 1);
        if (++letters > 3)
            return 0;
    }
    if (*s == '$')
        s++;
    for (; *s >= '0' && *s <= '9'; s++)
    {
        row = row * 10 + (*s - '0');
        if (++digits > 7)
            return 0;
    }
    if (!letters || !digits || *s || !row)
        return 0;
    *r = (int)(row - 1);
    *c = (int)(col - 1);
    return 1;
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

/* target (a relationship's) from the part base: xl/workbook.xml and
   worksheets/sheet1.xml make xl/worksheets/sheet1.xml */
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

/* The relationships part of a part: xl/_rels/workbook.xml.rels */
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
   ending with type_tail; 1 if found */
static int
rel_target(const char *rels, size_t len, const char *id, const char *type_tail,
           char *out, size_t size)
{
    XML x;
    XTOK t;
    char buf[MAX_PATH_A];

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
        if (xml_attr(&t, "Target", out, size))
            return 1;
    }
    return 0;
}

/* Shared strings ---------------------------------------------------------- */

typedef struct STRINGS
{
    wchar_t **s;
    int count, cap;
} STRINGS;

static void
strings_free(STRINGS *st)
{
    int i;
    for (i = 0; i < st->count; i++)
        free(st->s[i]);
    free(st->s);
    memset(st, 0, sizeof(*st));
}

/* The <si> items: the text of their <t>, phonetic runs (<rPh>) left out */
static int
parse_strings(const char *data, size_t len, STRINGS *st)
{
    XML x;
    XTOK t;
    WBUF b = { 0 };
    int in_si = 0, in_t = 0, in_rph = 0;

    x.p = data;
    x.end = data + len;
    while (xml_next(&x, &t) != X_EOF)
    {
        if (t.type == X_OPEN)
        {
            if (is(&t, "si"))
            {
                wb_reset(&b);
                in_si = !t.empty;
                in_t = in_rph = 0;
                if (t.empty)
                    goto add;
            }
            else if (is(&t, "rPh") && !t.empty)
            {
                in_rph = 1;
            }
            else if (is(&t, "t") && !t.empty)
            {
                in_t = 1;
            }
        }
        else if (t.type == X_CLOSE)
        {
            if (is(&t, "t"))
            {
                in_t = 0;
            }
            else if (is(&t, "rPh"))
            {
                in_rph = 0;
            }
            else if (is(&t, "si") && in_si)
            {
                in_si = 0;
                goto add;
            }
        }
        else if (t.type == X_TEXT && in_si && in_t && !in_rph)
        {
            wb_add_xml(&b, t.text, t.tend, !t.cdata);
        }
        continue;

    add:
        if (st->count == st->cap)
        {
            int cap = st->cap ? st->cap * 2 : 256;
            wchar_t **grown = realloc(st->s, (size_t)cap * sizeof(wchar_t *));
            if (!grown)
                b.oom = 1;
            else
            {
                st->s = grown;
                st->cap = cap;
            }
        }
        if (!b.oom)
        {
            wchar_t *copy = sheet_strdup(wb_str(&b));
            if (!copy)
                b.oom = 1;
            else
            {
                ooxml_unescape(copy);
                st->s[st->count++] = copy;
            }
        }
        if (b.oom)
            break;
    }
    free(b.s);
    return b.oom ? -2 : 0;
}

/* Styles ------------------------------------------------------------------ */

typedef struct STYLES
{
    FORMAT *xf;                 /* by cell style index (the s of a cell) */
    int nxf;
} STYLES;

typedef struct NUMFMT
{
    int id;
    FORMAT f;                   /* percent and decimals */
} NUMFMT;

static FORMAT
plain_format(void)
{
    FORMAT f;
    memset(&f, 0, sizeof(f));
    f.decimals = DECIMALS_GENERAL;
    return f;
}

/* A number format code (#,##0.00, 0%, dd/mm/yyyy...) as decimals and
   percent; general for dates, times, scientific and text */
static void
format_code(const char *code, FORMAT *f)
{
    const char *p;
    int dot = 0, dec = 0, digits = 0, pct = 0;

    f->decimals = DECIMALS_GENERAL;
    f->percent = 0;
    for (p = code; *p && *p != ';'; p++)
    {
        char c = *p;
        if (c == '"')
        {
            for (p++; *p && *p != '"'; p++)
                ;
            if (!*p)
                break;
            continue;
        }
        if (c == '\\' || c == '_' || c == '*')
        {
            if (p[1])
                p++;
            continue;
        }
        if (c == '[')
        {
            const char *close = strchr(p, ']');
            if (!close)
                break;
            p = close;
            continue;
        }
        if (c == '0' || c == '#' || c == '?')
        {
            digits++;
            if (dot)
                dec++;
        }
        else if (c == '.')
        {
            dot = 1;
        }
        else if (c == '%')
        {
            pct = 1;
        }
        else if (c == 'E' || c == 'e' || c == '@' || strchr("yYmMdDhHsS", c))
        {
            /* scientific, text, a date or a time */
            return;
        }
    }
    if (!digits)
        return;
    f->percent = (unsigned char)pct;
    f->decimals = (signed char)(dec > DECIMALS_MAX ? DECIMALS_MAX : dec);
}

/* The built-in number formats of ECMA-376 18.8.30 that have digits */
static void
builtin_format(int id, FORMAT *f)
{
    f->decimals = DECIMALS_GENERAL;
    f->percent = 0;
    switch (id)
    {
    case 1: case 3: case 37: case 38:
        f->decimals = 0;
        break;
    case 2: case 4: case 39: case 40:
        f->decimals = 2;
        break;
    case 9:
        f->decimals = 0;
        f->percent = 1;
        break;
    case 10:
        f->decimals = 2;
        f->percent = 1;
        break;
    }
}

static int
parse_styles(const char *data, size_t len, STYLES *sty)
{
    XML x;
    XTOK t;
    NUMFMT *fmts = NULL;
    unsigned char *fonts = NULL;    /* bit 0 bold, bit 1 italic */
    int nfmts = 0, nfonts = 0, capfmts = 0, capfonts = 0, capxf = 0;
    int section = 0, in_font = 0, in_xf = 0, oom = 0, i;
    enum { S_NONE, S_NUMFMTS, S_FONTS, S_CELLXFS };
    char buf[256];

    x.p = data;
    x.end = data + len;
    while (!oom && xml_next(&x, &t) != X_EOF)
    {
        if (t.type == X_CLOSE)
        {
            if ((section == S_NUMFMTS && is(&t, "numFmts")) ||
                (section == S_FONTS && is(&t, "fonts")) ||
                (section == S_CELLXFS && is(&t, "cellXfs")))
            {
                section = S_NONE;
            }
            else if (is(&t, "font"))
            {
                in_font = 0;
            }
            else if (is(&t, "xf"))
            {
                in_xf = 0;
            }
            continue;
        }
        if (t.type != X_OPEN)
            continue;

        if (section == S_NONE)
        {
            if (t.empty)
                continue;
            if (is(&t, "numFmts"))
                section = S_NUMFMTS;
            else if (is(&t, "fonts"))
                section = S_FONTS;
            else if (is(&t, "cellXfs"))
                section = S_CELLXFS;
        }
        else if (section == S_NUMFMTS && is(&t, "numFmt"))
        {
            if (nfmts == capfmts)
            {
                NUMFMT *grown;
                capfmts = capfmts ? capfmts * 2 : 16;
                grown = realloc(fmts, (size_t)capfmts * sizeof(NUMFMT));
                if (!grown)
                {
                    oom = 1;
                    break;
                }
                fmts = grown;
            }
            fmts[nfmts].id = (int)attr_long(&t, "numFmtId", -1);
            fmts[nfmts].f = plain_format();
            if (xml_attr(&t, "formatCode", buf, sizeof(buf)))
                format_code(buf, &fmts[nfmts].f);
            nfmts++;
        }
        else if (section == S_FONTS)
        {
            if (is(&t, "font"))
            {
                if (nfonts == capfonts)
                {
                    unsigned char *grown;
                    capfonts = capfonts ? capfonts * 2 : 16;
                    grown = realloc(fonts, (size_t)capfonts);
                    if (!grown)
                    {
                        oom = 1;
                        break;
                    }
                    fonts = grown;
                }
                fonts[nfonts++] = 0;
                in_font = !t.empty;
            }
            else if (in_font && is(&t, "b") && attr_on(&t, "val"))
            {
                fonts[nfonts - 1] |= 1;
            }
            else if (in_font && is(&t, "i") && attr_on(&t, "val"))
            {
                fonts[nfonts - 1] |= 2;
            }
        }
        else if (section == S_CELLXFS)
        {
            if (is(&t, "xf"))
            {
                FORMAT f = plain_format();
                long id = attr_long(&t, "numFmtId", 0), font = attr_long(&t, "fontId", 0);

                for (i = 0; i < nfmts; i++)
                {
                    if (fmts[i].id == id)
                        break;
                }
                if (i < nfmts)
                {
                    f.decimals = fmts[i].f.decimals;
                    f.percent = fmts[i].f.percent;
                }
                else
                {
                    builtin_format((int)id, &f);
                }
                if (font >= 0 && font < nfonts)
                {
                    f.bold = fonts[font] & 1;
                    f.italic = (fonts[font] >> 1) & 1;
                }
                if (sty->nxf == capxf)
                {
                    FORMAT *grown;
                    capxf = capxf ? capxf * 2 : 32;
                    grown = realloc(sty->xf, (size_t)capxf * sizeof(FORMAT));
                    if (!grown)
                    {
                        oom = 1;
                        break;
                    }
                    sty->xf = grown;
                }
                sty->xf[sty->nxf++] = f;
                in_xf = !t.empty;
            }
            else if (in_xf && is(&t, "alignment") && xml_attr(&t, "horizontal", buf, sizeof(buf)))
            {
                FORMAT *f = &sty->xf[sty->nxf - 1];
                if (!strcmp(buf, "left"))
                    f->align = ALIGN_LEFT;
                else if (!strcmp(buf, "center") || !strcmp(buf, "centerContinuous"))
                    f->align = ALIGN_CENTER;
                else if (!strcmp(buf, "right"))
                    f->align = ALIGN_RIGHT;
            }
        }
    }
    free(fmts);
    free(fonts);
    return oom ? -2 : 0;
}

/* The worksheet ---------------------------------------------------------- */

typedef struct SHARED
{
    int si, r, c;
    wchar_t *formula;           /* with its = */
} SHARED;

typedef struct LOAD
{
    SHEET *s;
    const STRINGS *strings;
    const STYLES *styles;
    SHARED *shared;
    int nshared, capshared;
    int notes, kept, oom;
} LOAD;

/* Excel's prefixes of the functions newer than 2007 (_xlfn.CONCAT) and of
   worksheet functions (_xlws.), left out */
static void
strip_prefixes(wchar_t *f)
{
    wchar_t *src, *dst;
    int quoted = 0;

    for (src = dst = f; *src; )
    {
        if (*src == '"')
            quoted = !quoted;
        if (!quoted && *src == '_' &&
            (!wcsncmp(src, L"_xlfn.", 6) || !wcsncmp(src, L"_xlws.", 6)))
        {
            src += 6;
            continue;
        }
        *dst++ = *src++;
    }
    *dst = 0;
}

/* Text as the input of a cell: with ' when it would read as something
   else (a number, TRUE, a formula) */
static int
needs_quote(const wchar_t *text)
{
    double x;
    int percent;
    return text[0] == '=' || text[0] == '\'' || sheet_parse_number(text, &x, &percent) ||
           ascii_ieq(text, L"TRUE") || ascii_ieq(text, L"FALSE");
}

static void
set_cell(LOAD *ld, int r, int c, const wchar_t *input, const FORMAT *f)
{
    CELLSNAP snap;
    wchar_t *copy = NULL;

    snap.present = 1;
    snap.format = *f;
    snap.input = NULL;
    if (input && input[0])
    {
        size_t len = wcslen(input);
        if (len > SHEET_MAX_INPUT)
        {
            copy = malloc((SHEET_MAX_INPUT + 1) * sizeof(wchar_t));
            if (!copy)
            {
                ld->oom = 1;
                return;
            }
            memcpy(copy, input, SHEET_MAX_INPUT * sizeof(wchar_t));
            copy[SHEET_MAX_INPUT] = 0;
            input = copy;
        }
        snap.input = (wchar_t *)input;
    }
    else if (sheet_format_is_default(f))
    {
        return;
    }
    sheet_unsnap(ld->s, r, c, &snap);
    free(copy);
}

/* The input of a constant: the value v of type t (s, str, b, e, n...) */
static void
constant_input(LOAD *ld, const char *type, const WBUF *v, const WBUF *inl, WBUF *out)
{
    const wchar_t *text = NULL;
    wb_reset(out);

    if (!strcmp(type, "s"))
    {
        long i = wcstol(wb_str(v), NULL, 10);
        if (i >= 0 && i < ld->strings->count)
            text = ld->strings->s[i];
    }
    else if (!strcmp(type, "inlineStr"))
    {
        text = wb_str(inl);
    }
    else if (!strcmp(type, "b"))
    {
        text = wcstol(wb_str(v), NULL, 10) ? L"TRUE" : L"FALSE";
        while (*text)
            wb_add(out, *text++);
        return;
    }
    else if (!strcmp(type, "str") || !strcmp(type, "e") || !strcmp(type, "d"))
    {
        text = wb_str(v);
    }
    else
    {
        /* a number, as 15 digits (what Excel shows of it) */
        double x;
        int percent;
        char num[40], *e;
        if (v->len && sheet_parse_number(wb_str(v), &x, &percent))
        {
            snprintf(num, sizeof(num), "%.15g", x);
            num[sizeof(num) - 1] = 0;
            for (e = num; *e; e++)
                wb_add(out, (wchar_t)(*e == 'e' ? 'E' : *e));
            return;
        }
        text = wb_str(v);
    }
    if (!text || !text[0])
        return;
    if (needs_quote(text))
        wb_add(out, '\'');
    while (*text)
        wb_add(out, *text++);
}

static const wchar_t *
shared_formula(LOAD *ld, int si, int r, int c, wchar_t **made)
{
    int i;
    *made = NULL;
    for (i = 0; i < ld->nshared; i++)
    {
        if (ld->shared[i].si == si)
        {
            *made = sheet_shift_formula(ld->shared[i].formula, r - ld->shared[i].r,
                                        c - ld->shared[i].c);
            if (!*made)
                ld->oom = 1;
            return *made;
        }
    }
    return NULL;
}

static void
keep_shared(LOAD *ld, int si, int r, int c, const wchar_t *formula)
{
    wchar_t *copy;
    if (ld->nshared == ld->capshared)
    {
        int cap = ld->capshared ? ld->capshared * 2 : 32;
        SHARED *grown = realloc(ld->shared, (size_t)cap * sizeof(SHARED));
        if (!grown)
        {
            ld->oom = 1;
            return;
        }
        ld->shared = grown;
        ld->capshared = cap;
    }
    copy = sheet_strdup(formula);
    if (!copy)
    {
        ld->oom = 1;
        return;
    }
    ld->shared[ld->nshared].si = si;
    ld->shared[ld->nshared].r = r;
    ld->shared[ld->nshared].c = c;
    ld->shared[ld->nshared].formula = copy;
    ld->nshared++;
}

/* Excel's column width (characters) as pixels here */
static int
width_pixels(double chars)
{
    double px = (chars * 7.0 + 5.0) * SHEET_DEFAULT_WIDTH / EXCEL_DEFAULT_PX;
    int w = (int)(px + 0.5);
    if (w < 8)
        w = 8;
    if (w > 1000)
        w = 1000;
    return w == SHEET_DEFAULT_WIDTH ? 0 : w;
}

static int
parse_worksheet(LOAD *ld, const char *data, size_t len)
{
    XML x;
    XTOK t;
    WBUF v = { 0 }, f = { 0 }, inl = { 0 }, input = { 0 };
    char type[16], ref[32], ftype[16];
    int row = -1, col = 0, r = 0, c = 0, xf = 0, si = -1, has_f = 0, has_v = 0;
    int in_c = 0, in_v = 0, in_f = 0, in_is = 0, in_t = 0, in_rph = 0, i;
    int default_width = 0;

    x.p = data;
    x.end = data + len;
    while (!ld->oom && xml_next(&x, &t) != X_EOF)
    {
        if (t.type == X_TEXT)
        {
            if (in_v)
                wb_add_xml(&v, t.text, t.tend, !t.cdata);
            else if (in_f)
                wb_add_xml(&f, t.text, t.tend, !t.cdata);
            else if (in_is && in_t && !in_rph)
                wb_add_xml(&inl, t.text, t.tend, !t.cdata);
            continue;
        }
        if (t.type == X_OPEN)
        {
            if (is(&t, "sheetFormatPr") && xml_attr(&t, "defaultColWidth", ref, sizeof(ref)))
            {
                default_width = width_pixels(strtod(ref, NULL));
            }
            else if (is(&t, "col") && xml_attr(&t, "width", ref, sizeof(ref)))
            {
                long lo = attr_long(&t, "min", 0), hi = attr_long(&t, "max", 0);
                int w = width_pixels(strtod(ref, NULL));
                for (i = (int)lo - 1; i < hi && i < SHEET_COLS; i++)
                {
                    if (i >= 0)
                        ld->s->colwidth[i] = w ? w : -1;  /* -1: set, the default */
                }
            }
            else if (is(&t, "row"))
            {
                row = (int)attr_long(&t, "r", row + 2) - 1;
                col = 0;
            }
            else if (is(&t, "c"))
            {
                if (!xml_attr(&t, "r", ref, sizeof(ref)) || !parse_cellref(ref, &r, &c))
                {
                    r = row < 0 ? 0 : row;
                    c = col;
                }
                col = c + 1;
                if (row < 0)
                    row = r;
                xf = (int)attr_long(&t, "s", 0);
                if (!xml_attr(&t, "t", type, sizeof(type)))
                    strcpy(type, "n");
                wb_reset(&v);
                wb_reset(&f);
                wb_reset(&inl);
                has_f = has_v = 0;
                si = -1;
                ftype[0] = 0;
                in_c = 1;
                if (t.empty)
                    goto cell;
            }
            else if (in_c && is(&t, "v"))
            {
                has_v = 1;
                in_v = !t.empty;
            }
            else if (in_c && is(&t, "f"))
            {
                has_f = 1;
                if (!xml_attr(&t, "t", ftype, sizeof(ftype)))
                    ftype[0] = 0;
                si = (int)attr_long(&t, "si", -1);
                in_f = !t.empty;
            }
            else if (in_c && is(&t, "is") && !t.empty)
            {
                in_is = 1;
            }
            else if (in_is && is(&t, "rPh") && !t.empty)
            {
                in_rph = 1;
            }
            else if (in_is && is(&t, "t") && !t.empty)
            {
                in_t = 1;
            }
            continue;
        }
        if (t.type != X_CLOSE)
            continue;
        if (is(&t, "v"))
            in_v = 0;
        else if (is(&t, "f"))
            in_f = 0;
        else if (is(&t, "t"))
            in_t = 0;
        else if (is(&t, "rPh"))
            in_rph = 0;
        else if (is(&t, "is"))
            in_is = 0;
        else if (is(&t, "c") && in_c)
            goto cell;
        continue;

    cell:
        /* the end of a cell: its input and format */
        in_c = in_v = in_f = in_is = in_t = in_rph = 0;
        if (v.oom || f.oom || inl.oom)
        {
            ld->oom = 1;
            break;
        }
        ooxml_unescape(inl.s);
        if (!strcmp(type, "str") || !strcmp(type, "inlineStr"))
            ooxml_unescape(v.s);
        {
            FORMAT fm = xf >= 0 && xf < ld->styles->nxf ? ld->styles->xf[xf] : plain_format();
            const wchar_t *formula = NULL;
            wchar_t *made = NULL;
            int content = has_v || has_f || inl.len;

            if (r >= SHEET_ROWS || c >= SHEET_COLS)
            {
                if (content)
                    ld->notes |= XLSX_TRUNCATED;
                continue;
            }
            if (has_f && f.len)
            {
                /* the formula of the cell, with its = */
                wb_reset(&input);
                wb_add(&input, '=');
                for (i = 0; i < (int)f.len; i++)
                    wb_add(&input, f.s[i]);
                if (input.oom)
                {
                    ld->oom = 1;
                    break;
                }
                strip_prefixes(input.s);
                if (!strcmp(ftype, "shared") && si >= 0)
                    keep_shared(ld, si, r, c, input.s);
                formula = input.s;
            }
            else if (has_f && !strcmp(ftype, "shared") && si >= 0)
            {
                formula = shared_formula(ld, si, r, c, &made);
            }

            if (formula && sheet_formula_known(formula))
            {
                set_cell(ld, r, c, formula, &fm);
            }
            else
            {
                if (formula)
                    ld->kept++;
                constant_input(ld, type, &v, &inl, &input);
                if (input.oom)
                {
                    free(made);
                    ld->oom = 1;
                    break;
                }
                set_cell(ld, r, c, wb_str(&input), &fm);
            }
            free(made);
        }
    }

    /* the default width of the sheet, for the columns without their own */
    for (i = 0; i < SHEET_COLS; i++)
    {
        if (ld->s->colwidth[i] == -1)
            ld->s->colwidth[i] = 0;
        else if (!ld->s->colwidth[i])
            ld->s->colwidth[i] = default_width;
    }
    free(v.s);
    free(f.s);
    free(inl.s);
    free(input.s);
    return ld->oom ? -2 : 0;
}

/* -1: not a workbook, -2: out of memory, -3: a part too large */
int
sheet_load_xlsx(SHEET *s, FILE *f, int *notes, int *kept)
{
    zlib_filefunc64_def io;
    unzFile uf;
    char book[MAX_PATH_A] = "xl/workbook.xml", path[MAX_PATH_A], target[MAX_PATH_A];
    char sheetpath[MAX_PATH_A] = "", id[64] = "";
    char *rels = NULL, *data = NULL;
    size_t len, rlen = 0;
    int status, result = 0, sheets = 0, i;
    STRINGS strings = { 0 };
    STYLES styles = { 0 };
    LOAD ld;
    XML x;
    XTOK t;

    *notes = 0;
    *kept = 0;
    io_fill(&io);
    uf = unzOpen2_64(f, &io);
    if (!uf)
        return -1;

    /* the workbook: from the package relationships */
    data = read_part(uf, "_rels/.rels", &len, &status);
    if (data && rel_target(data, len, NULL, "/officeDocument", target, sizeof(target)))
        part_path("", target, book, sizeof(book));
    free(data);

    data = read_part(uf, book, &len, &status);
    if (!data)
    {
        result = status == PART_MISSING || status == PART_BAD ? -1 : status;
        goto done;
    }
    x.p = data;
    x.end = data + len;
    while (xml_next(&x, &t) != X_EOF)
    {
        if (t.type == X_OPEN && is(&t, "sheet"))
        {
            if (!sheets++)
                xml_attr(&t, "id", id, sizeof(id));
        }
    }
    free(data);
    data = NULL;
    if (sheets > 1)
        *notes |= XLSX_MORE_SHEETS;

    rels_path(book, path, sizeof(path));
    rels = read_part(uf, path, &rlen, &status);
    if (rels && id[0] && rel_target(rels, rlen, id, NULL, target, sizeof(target)))
        part_path(book, target, sheetpath, sizeof(sheetpath));
    if (!sheetpath[0])
        part_path(book, "worksheets/sheet1.xml", sheetpath, sizeof(sheetpath));

    /* the shared strings and the styles */
    if (rels && rel_target(rels, rlen, NULL, "/sharedStrings", target, sizeof(target)))
        part_path(book, target, path, sizeof(path));
    else
        part_path(book, "sharedStrings.xml", path, sizeof(path));
    data = read_part(uf, path, &len, &status);
    if (data)
    {
        result = parse_strings(data, len, &strings);
        free(data);
        data = NULL;
    }
    else if (status != PART_MISSING)
    {
        result = status == PART_BAD ? -1 : status;
    }
    if (result)
        goto done;

    if (rels && rel_target(rels, rlen, NULL, "/styles", target, sizeof(target)))
        part_path(book, target, path, sizeof(path));
    else
        part_path(book, "styles.xml", path, sizeof(path));
    data = read_part(uf, path, &len, &status);
    if (data)
    {
        result = parse_styles(data, len, &styles);
        free(data);
        data = NULL;
    }
    else if (status != PART_MISSING)
    {
        result = status == PART_BAD ? -1 : status;
    }
    if (result)
        goto done;

    data = read_part(uf, sheetpath, &len, &status);
    if (!data)
    {
        result = status == PART_MISSING || status == PART_BAD ? -1 : status;
        goto done;
    }
    memset(&ld, 0, sizeof(ld));
    ld.s = s;
    ld.strings = &strings;
    ld.styles = &styles;
    result = parse_worksheet(&ld, data, len);
    for (i = 0; i < ld.nshared; i++)
        free(ld.shared[i].formula);
    free(ld.shared);
    *notes |= ld.notes;
    *kept = ld.kept;
    if (ld.kept)
        *notes |= XLSX_VALUES_KEPT;

done:
    free(data);
    free(rels);
    strings_free(&strings);
    free(styles.xf);
    unzClose(uf);
    return result;
}

/* Writing ---------------------------------------------------------------- */

typedef struct OBUF
{
    zipFile zf;
    char *data;
    size_t len;
    int err;
} OBUF;

static void
ob_flush(OBUF *b)
{
    if (b->len && !b->err && zipWriteInFileInZip(b->zf, b->data, (unsigned)b->len) != ZIP_OK)
        b->err = 1;
    b->len = 0;
}

static void
ob_add(OBUF *b, const char *s, size_t n)
{
    while (n)
    {
        size_t room = FLUSH_SIZE - b->len;
        if (!room)
        {
            ob_flush(b);
            continue;
        }
        if (room > n)
            room = n;
        memcpy(b->data + b->len, s, room);
        b->len += room;
        s += room;
        n -= room;
    }
}

static void
ob_str(OBUF *b, const char *s)
{
    ob_add(b, s, strlen(s));
}

static void
ob_int(OBUF *b, const char *before, long n, const char *after)
{
    char num[24];
    sprintf(num, "%ld", n);
    ob_str(b, before);
    ob_str(b, num);
    ob_str(b, after);
}

enum { TEXT_STRING, TEXT_FORMULA };

/* Text as XML (attribute-safe): a string with the _xHHHH_ escapes of its
   control characters and of an _x it has that would read as one */
static void
ob_text(OBUF *b, const wchar_t *s, int kind)
{
    char out[8];
    for (; *s; s++)
    {
        unsigned long cp = (unsigned long)*s;
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000)
        {
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned long)s[1] - 0xDC00);
            s++;
        }
        switch (cp)
        {
        case '&': ob_str(b, "&amp;"); continue;
        case '<': ob_str(b, "&lt;"); continue;
        case '>': ob_str(b, "&gt;"); continue;
        case '"': ob_str(b, "&quot;"); continue;
        }
        if (kind == TEXT_STRING)
        {
            if ((cp < 0x20 && cp != '\t' && cp != '\n') || cp == 0xFFFE || cp == 0xFFFF)
            {
                sprintf(out, "_x%04lX_", cp);
                ob_str(b, out);
                continue;
            }
            if (cp == '_' && s[1] == 'x' && hex_digit(s[2]) >= 0 && hex_digit(s[3]) >= 0 &&
                hex_digit(s[4]) >= 0 && hex_digit(s[5]) >= 0 && s[6] == '_')
            {
                ob_str(b, "_x005F_");
                continue;
            }
        }
        else if (cp < 0x20 && cp != '\t' && cp != '\n')
        {
            continue;
        }
        ob_add(b, out, (size_t)put_utf8(out, cp));
    }
}

static int
is_name_char(wchar_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '.' || c == '$';
}

/* A formula as Excel stores it: without its =, in capitals out of its
   strings (sum(a1) is SUM(A1)), and CONCAT (Excel 2016) as _xlfn.CONCAT */
static void
ob_formula(OBUF *b, const wchar_t *f)
{
    static const wchar_t newer[] = L"_xlfn.";
    const wchar_t *p, *q;
    int quoted = 0;
    WBUF out = { 0 };

    for (p = f; *p; p++)
    {
        wchar_t ch = *p;
        if (ch == '"')
            quoted = !quoted;
        if (!quoted)
        {
            if (ch >= 'a' && ch <= 'z')
                ch = (wchar_t)(ch - 32);
            if ((p == f || !is_name_char(p[-1])) &&
                (p[0] | 0x20) == 'c' && (p[1] | 0x20) == 'o' && (p[2] | 0x20) == 'n' &&
                (p[3] | 0x20) == 'c' && (p[4] | 0x20) == 'a' && (p[5] | 0x20) == 't' &&
                p[6] == '(')
            {
                for (q = newer; *q; q++)
                    wb_add(&out, *q);
            }
        }
        wb_add(&out, ch);
    }
    if (out.oom)
        b->err = 1;
    else
        ob_text(b, wb_str(&out), TEXT_FORMULA);
    free(out.s);
}

static void
ob_number(OBUF *b, double x)
{
    char num[40];
    snprintf(num, sizeof(num), "%.15g", x);
    num[sizeof(num) - 1] = 0;
    if (strtod(num, NULL) != x)
    {
        snprintf(num, sizeof(num), "%.17g", x);
        num[sizeof(num) - 1] = 0;
    }
    ob_str(b, num);
}

static void
begin_part(OBUF *b, const char *name)
{
    zip_fileinfo zi;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);

    memset(&zi, 0, sizeof(zi));
    if (tm)
    {
        zi.tmz_date.tm_sec = (uInt)tm->tm_sec;
        zi.tmz_date.tm_min = (uInt)tm->tm_min;
        zi.tmz_date.tm_hour = (uInt)tm->tm_hour;
        zi.tmz_date.tm_mday = (uInt)tm->tm_mday;
        zi.tmz_date.tm_mon = (uInt)tm->tm_mon;
        zi.tmz_date.tm_year = (uInt)tm->tm_year + 1900;
    }
    if (!b->err && zipOpenNewFileInZip(b->zf, name, &zi, NULL, 0, NULL, 0, NULL,
                                       Z_DEFLATED, Z_DEFAULT_COMPRESSION) != ZIP_OK)
    {
        b->err = 1;
    }
    ob_str(b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n");
}

static void
end_part(OBUF *b)
{
    ob_flush(b);
    if (!b->err && zipCloseFileInZip(b->zf) != ZIP_OK)
        b->err = 1;
}

#define NS_MAIN "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
#define NS_REL  "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
#define NS_PKG  "http://schemas.openxmlformats.org/package/2006/relationships"
#define CT_BASE "application/vnd.openxmlformats-officedocument.spreadsheetml."

/* A format as a key of 9 bits: bold, italic, alignment, percent, decimals */
#define FORMAT_KEYS 512
static int
format_key(const FORMAT *f)
{
    return (f->bold ? 1 : 0) | (f->italic ? 2 : 0) | ((f->align & 3) << 2) |
           (f->percent ? 16 : 0) | ((f->decimals + 1) << 5);
}

/* The number format of decimals and percent: built-in, or 164 on (custom);
   a percent of general decimals is 0%, as Excel makes 50% typed */
static int
numfmt_id(int percent, int decimals)
{
    if (decimals < 0)
        return percent ? 9 : 0;
    if (decimals == 0)
        return percent ? 9 : 1;
    if (decimals == 2)
        return percent ? 10 : 2;
    return 164 + (percent ? DECIMALS_MAX + 1 : 0) + decimals;
}

static void
write_styles(OBUF *b, const FORMAT *xfs, int nxf)
{
    unsigned char custom[2 * (DECIMALS_MAX + 1)];
    int i, j, count = 0;

    memset(custom, 0, sizeof(custom));
    for (i = 0; i < nxf; i++)
    {
        int id = numfmt_id(xfs[i].percent, xfs[i].decimals);
        if (id >= 164 && !custom[id - 164])
        {
            custom[id - 164] = 1;
            count++;
        }
    }

    begin_part(b, "xl/styles.xml");
    ob_str(b, "<styleSheet xmlns=\"" NS_MAIN "\">");
    if (count)
    {
        ob_int(b, "<numFmts count=\"", count, "\">");
        for (i = 0; i < 2 * (DECIMALS_MAX + 1); i++)
        {
            int percent = i > DECIMALS_MAX, decimals = i % (DECIMALS_MAX + 1);
            if (!custom[i])
                continue;
            ob_int(b, "<numFmt numFmtId=\"", 164 + i, "\" formatCode=\"0.");
            for (j = 0; j < decimals; j++)
                ob_str(b, "0");
            ob_str(b, percent ? "%\"/>" : "\"/>");
        }
        ob_str(b, "</numFmts>");
    }
    ob_str(b, "<fonts count=\"4\">"
              "<font><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font>"
              "<font><b/><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font>"
              "<font><i/><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font>"
              "<font><b/><i/><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font>"
              "</fonts>"
              "<fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill>"
              "<fill><patternFill patternType=\"gray125\"/></fill></fills>"
              "<borders count=\"1\"><border><left/><right/><top/><bottom/><diagonal/></border></borders>"
              "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>");
    ob_int(b, "<cellXfs count=\"", nxf, "\">");
    for (i = 0; i < nxf; i++)
    {
        const FORMAT *f = &xfs[i];
        int font = (f->bold ? 1 : 0) | (f->italic ? 2 : 0);
        int id = numfmt_id(f->percent, f->decimals);

        ob_int(b, "<xf numFmtId=\"", id, "\"");
        ob_int(b, " fontId=\"", font, "\" fillId=\"0\" borderId=\"0\" xfId=\"0\"");
        if (id)
            ob_str(b, " applyNumberFormat=\"1\"");
        if (font)
            ob_str(b, " applyFont=\"1\"");
        if (f->align != ALIGN_GENERAL)
        {
            ob_str(b, " applyAlignment=\"1\"><alignment horizontal=\"");
            ob_str(b, f->align == ALIGN_LEFT ? "left" : f->align == ALIGN_CENTER ? "center" : "right");
            ob_str(b, "\"/></xf>");
        }
        else
        {
            ob_str(b, "/>");
        }
    }
    ob_str(b, "</cellXfs><cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/>"
              "</cellStyles></styleSheet>");
    end_part(b);
}

static void
ob_ref(OBUF *b, int r, int c)
{
    wchar_t col[4];
    char ref[16];
    int i;
    sheet_col_name(c, col);
    for (i = 0; col[i]; i++)
        ref[i] = (char)col[i];
    sprintf(ref + i, "%d", r + 1);
    ob_str(b, ref);
}

/* An error value as Excel has it: #CIRC! and #ERROR! are #VALUE! there */
static void
ob_error(OBUF *b, int err)
{
    const wchar_t *text = sheet_error_text(err == E_CIRC || err == E_ERROR ? E_VALUE : err);
    ob_text(b, text, TEXT_FORMULA);
}

static void
write_cell(OBUF *b, const CELL *cell, int r, int c, int xf)
{
    const VALUE *v = &cell->value;

    ob_str(b, "<c r=\"");
    ob_ref(b, r, c);
    ob_str(b, "\"");
    if (xf)
        ob_int(b, " s=\"", xf, "\"");

    if (cell->formula && cell->expr)
    {
        if (v->type == V_STR)
            ob_str(b, " t=\"str\"");
        else if (v->type == V_BOOL)
            ob_str(b, " t=\"b\"");
        else if (v->type == V_ERR)
            ob_str(b, " t=\"e\"");
        ob_str(b, "><f>");
        ob_formula(b, cell->input + 1);
        ob_str(b, "</f>");
        switch (v->type)
        {
        case V_NUM:
            ob_str(b, "<v>");
            ob_number(b, v->num);
            ob_str(b, "</v>");
            break;
        case V_STR:
            ob_str(b, "<v>");
            ob_text(b, v->str ? v->str : L"", TEXT_STRING);
            ob_str(b, "</v>");
            break;
        case V_BOOL:
            ob_str(b, v->num ? "<v>1</v>" : "<v>0</v>");
            break;
        case V_ERR:
            ob_str(b, "<v>");
            ob_error(b, v->err);
            ob_str(b, "</v>");
            break;
        }
        ob_str(b, "</c>");
        return;
    }
    if (cell->formula)
    {
        /* a formula that does not parse: its text */
        ob_str(b, " t=\"inlineStr\"><is><t xml:space=\"preserve\">");
        ob_text(b, cell->input, TEXT_STRING);
        ob_str(b, "</t></is></c>");
        return;
    }
    switch (v->type)
    {
    case V_NUM:
        ob_str(b, "><v>");
        ob_number(b, v->num);
        ob_str(b, "</v></c>");
        break;
    case V_STR:
        ob_str(b, " t=\"inlineStr\"><is><t xml:space=\"preserve\">");
        ob_text(b, v->str ? v->str : L"", TEXT_STRING);
        ob_str(b, "</t></is></c>");
        break;
    case V_BOOL:
        ob_str(b, v->num ? " t=\"b\"><v>1</v></c>" : " t=\"b\"><v>0</v></c>");
        break;
    case V_ERR:
        ob_str(b, " t=\"e\"><v>");
        ob_error(b, v->err);
        ob_str(b, "</v></c>");
        break;
    default:
        ob_str(b, "/>");
        break;
    }
}

int
sheet_save_xlsx(const SHEET *s, FILE *f)
{
    zlib_filefunc64_def io;
    OBUF b;
    short keymap[FORMAT_KEYS];
    FORMAT xfs[FORMAT_KEYS];
    int nxf = 1, r, c, any;
    FORMAT plain = plain_format();

    /* the cell styles: the plain format first, then each one in use */
    for (r = 0; r < FORMAT_KEYS; r++)
        keymap[r] = -1;
    xfs[0] = plain;
    keymap[format_key(&plain)] = 0;
    for (r = 0; r < SHEET_ROWS; r++)
    {
        if (!s->rows[r])
            continue;
        for (c = 0; c < SHEET_COLS; c++)
        {
            const CELL *cell = s->rows[r][c];
            int key;
            if (!cell)
                continue;
            key = format_key(&cell->format);
            if (keymap[key] < 0)
            {
                keymap[key] = (short)nxf;
                xfs[nxf++] = cell->format;
            }
        }
    }

    memset(&b, 0, sizeof(b));
    b.data = malloc(FLUSH_SIZE);
    if (!b.data)
        return -1;
    io_fill(&io);
    b.zf = zipOpen2_64(f, APPEND_STATUS_CREATE, NULL, &io);
    if (!b.zf)
    {
        free(b.data);
        return -1;
    }

    begin_part(&b, "[Content_Types].xml");
    ob_str(&b, "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
               "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
               "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
               "<Override PartName=\"/xl/workbook.xml\" ContentType=\"" CT_BASE "sheet.main+xml\"/>"
               "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"" CT_BASE "worksheet+xml\"/>"
               "<Override PartName=\"/xl/styles.xml\" ContentType=\"" CT_BASE "styles+xml\"/>"
               "</Types>");
    end_part(&b);

    begin_part(&b, "_rels/.rels");
    ob_str(&b, "<Relationships xmlns=\"" NS_PKG "\">"
               "<Relationship Id=\"rId1\" Type=\"" NS_REL "/officeDocument\" Target=\"xl/workbook.xml\"/>"
               "</Relationships>");
    end_part(&b);

    begin_part(&b, "xl/workbook.xml");
    ob_str(&b, "<workbook xmlns=\"" NS_MAIN "\" xmlns:r=\"" NS_REL "\">"
               "<sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets>"
               "<calcPr fullCalcOnLoad=\"1\"/></workbook>");
    end_part(&b);

    begin_part(&b, "xl/_rels/workbook.xml.rels");
    ob_str(&b, "<Relationships xmlns=\"" NS_PKG "\">"
               "<Relationship Id=\"rId1\" Type=\"" NS_REL "/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
               "<Relationship Id=\"rId2\" Type=\"" NS_REL "/styles\" Target=\"styles.xml\"/>"
               "</Relationships>");
    end_part(&b);

    write_styles(&b, xfs, nxf);

    begin_part(&b, "xl/worksheets/sheet1.xml");
    ob_str(&b, "<worksheet xmlns=\"" NS_MAIN "\" xmlns:r=\"" NS_REL "\">");
    any = 0;
    for (c = 0; c < SHEET_COLS; c++)
    {
        char width[32];
        double chars = (s->colwidth[c] * EXCEL_DEFAULT_PX / SHEET_DEFAULT_WIDTH - 5.0) / 7.0;
        if (!s->colwidth[c])
            continue;
        if (!any++)
            ob_str(&b, "<cols>");
        ob_int(&b, "<col min=\"", c + 1, "\"");
        ob_int(&b, " max=\"", c + 1, "\" width=\"");
        snprintf(width, sizeof(width), "%.4f", chars < 0.1 ? 0.1 : chars);
        width[sizeof(width) - 1] = 0;
        ob_str(&b, width);
        ob_str(&b, "\" customWidth=\"1\"/>");
    }
    if (any)
        ob_str(&b, "</cols>");
    ob_str(&b, "<sheetData>");
    for (r = 0; r < SHEET_ROWS; r++)
    {
        if (!s->rows[r])
            continue;
        any = 0;
        for (c = 0; c < SHEET_COLS; c++)
        {
            const CELL *cell = s->rows[r][c];
            if (!cell)
                continue;
            if (!any++)
                ob_int(&b, "<row r=\"", r + 1, "\">");
            write_cell(&b, cell, r, c, keymap[format_key(&cell->format)]);
        }
        if (any)
            ob_str(&b, "</row>");
    }
    ob_str(&b, "</sheetData></worksheet>");
    end_part(&b);

    if (zipClose(b.zf, NULL) != ZIP_OK)
        b.err = 1;
    free(b.data);
    return b.err || ferror(f) ? -1 : 0;
}
