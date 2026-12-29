/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Spreadsheet: the native file format and CSV
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The native format (.sheet) is UTF-8 text, one line per item, its fields
 * separated by tabs:
 *
 *   ReactOS Spreadsheet 1
 *   width <TAB> B <TAB> 96
 *   cell <TAB> A1 <TAB> b,i,r,d2,p <TAB> =SUM(B1:B3)
 *
 * a cell's format being b (bold), i (italic), l, c or r (alignment), d<n>
 * (decimals) and p (percent), and its input with \t, \n, \r and \\ for
 * those characters. Lines of other kinds are left out when read, for the
 * versions to come.
 *
 * CSV is written as UTF-8 with its byte order mark (as spreadsheets read
 * it), the values as shown, comma separated. When read, the separator is
 * the most frequent of comma, semicolon and tab on the first line; with
 * semicolons a number may have a decimal comma (1,5), as the CSV of a
 * spreadsheet in Portuguese or German. A file that is not UTF-8 is read
 * as Windows-1252.
 */

#include <stdlib.h>
#include <string.h>
#include "sheet.h"

#define MAX_FILE    (8 * 1024 * 1024)
#define HEADER      "ReactOS Spreadsheet"

/* Windows-1252 0x80 to 0x9F */
static const unsigned short cp1252[32] =
{
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
};

/* Text encoding ----------------------------------------------------------- */

static void
put_char(FILE *f, unsigned long cp)
{
    if (cp < 0x80)
    {
        fputc((int)cp, f);
    }
    else if (cp < 0x800)
    {
        fputc(0xC0 | (int)(cp >> 6), f);
        fputc(0x80 | (int)(cp & 0x3F), f);
    }
    else if (cp < 0x10000)
    {
        fputc(0xE0 | (int)(cp >> 12), f);
        fputc(0x80 | (int)((cp >> 6) & 0x3F), f);
        fputc(0x80 | (int)(cp & 0x3F), f);
    }
    else
    {
        fputc(0xF0 | (int)(cp >> 18), f);
        fputc(0x80 | (int)((cp >> 12) & 0x3F), f);
        fputc(0x80 | (int)((cp >> 6) & 0x3F), f);
        fputc(0x80 | (int)(cp & 0x3F), f);
    }
}

static void
put_text(FILE *f, const wchar_t *s)
{
    for (; *s; s++)
    {
        unsigned long cp = (unsigned long)*s;
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp < 0xDC00 &&
            s[1] >= 0xDC00 && s[1] < 0xE000)
        {
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned long)s[1] - 0xDC00);
            s++;
        }
        put_char(f, cp);
    }
}

static void
put_ascii(FILE *f, const char *s)
{
    fputs(s, f);
}

/* Appends code point cp to out (UTF-16 or UTF-32 wchar_t) */
static wchar_t *
add_char(wchar_t *out, unsigned long cp)
{
    if (sizeof(wchar_t) == 2 && cp >= 0x10000)
    {
        cp -= 0x10000;
        *out++ = (wchar_t)(0xD800 + (cp >> 10));
        *out++ = (wchar_t)(0xDC00 + (cp & 0x3FF));
    }
    else
    {
        *out++ = (wchar_t)cp;
    }
    return out;
}

/* The length of a UTF-8 sequence at p (0 if not valid) and its code point */
static int
utf8_sequence(const unsigned char *p, const unsigned char *end, unsigned long *cp)
{
    int len, i;
    if (p[0] < 0x80)
    {
        *cp = p[0];
        return 1;
    }
    if ((p[0] & 0xE0) == 0xC0)
    {
        len = 2;
        *cp = p[0] & 0x1F;
    }
    else if ((p[0] & 0xF0) == 0xE0)
    {
        len = 3;
        *cp = p[0] & 0x0F;
    }
    else if ((p[0] & 0xF8) == 0xF0)
    {
        len = 4;
        *cp = p[0] & 0x07;
    }
    else
    {
        return 0;
    }
    if (end - p < len)
        return 0;
    for (i = 1; i < len; i++)
    {
        if ((p[i] & 0xC0) != 0x80)
            return 0;
        *cp = (*cp << 6) | (p[i] & 0x3F);
    }
    if (*cp > 0x10FFFF || (*cp >= 0xD800 && *cp < 0xE000) ||
        (len == 2 && *cp < 0x80) || (len == 3 && *cp < 0x800) || (len == 4 && *cp < 0x10000))
    {
        return 0;
    }
    return len;
}

/* The whole file as wide text (allocated): UTF-8, with or without its
   byte order mark, or else Windows-1252 */
static wchar_t *
read_text(FILE *f)
{
    unsigned char *data = NULL, *p, *end, *grown;
    size_t len = 0, size = 0, got;
    wchar_t *text, *out;
    unsigned long cp;
    int utf8 = 1, n;

    for (;;)
    {
        if (len == size)
        {
            if (size >= MAX_FILE)
                break;
            size = size ? size * 2 : 16384;
            grown = realloc(data, size);
            if (!grown)
            {
                free(data);
                return NULL;
            }
            data = grown;
        }
        got = fread(data + len, 1, size - len, f);
        if (!got)
            break;
        len += got;
    }
    if (!data)
        data = malloc(1);
    if (!data)
        return NULL;

    p = data;
    end = data + len;
    if (len >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF)
        p += 3;
    else
    {
        const unsigned char *q;
        for (q = p; q < end; q += n)
        {
            n = utf8_sequence(q, end, &cp);
            if (!n)
            {
                utf8 = 0;
                break;
            }
        }
    }

    text = malloc((len + 1) * 2 * sizeof(wchar_t));
    if (!text)
    {
        free(data);
        return NULL;
    }
    out = text;
    while (p < end)
    {
        if (utf8)
        {
            n = utf8_sequence(p, end, &cp);
            if (!n)
            {
                cp = 0xFFFD;
                n = 1;
            }
            p += n;
        }
        else
        {
            cp = *p++;
            if (cp >= 0x80 && cp < 0xA0)
                cp = cp1252[cp - 0x80];
        }
        if (cp)
            out = add_char(out, cp);
    }
    *out = 0;
    free(data);
    return text;
}

/* The next line of text (its end replaced by 0), or NULL */
static wchar_t *
next_line(wchar_t **pos)
{
    wchar_t *line = *pos, *p;
    if (!*line)
        return NULL;
    for (p = line; *p && *p != '\n'; p++)
        ;
    if (*p)
        *pos = p + 1;
    else
        *pos = p;
    if (p > line && p[-1] == '\r')
        p[-1] = 0;
    *p = 0;
    return line;
}

/* Native format ----------------------------------------------------------- */

static void
put_ref(FILE *f, int r, int c)
{
    wchar_t col[4];
    char row[12];
    sheet_col_name(c, col);
    put_text(f, col);
    sprintf(row, "%d", r + 1);
    put_ascii(f, row);
}

int
sheet_save_native(const SHEET *s, FILE *f)
{
    char buf[40];
    int r, c;

    put_ascii(f, HEADER " 1\r\n");
    for (c = 0; c < SHEET_COLS; c++)
    {
        wchar_t col[4];
        if (!s->colwidth[c])
            continue;
        sheet_col_name(c, col);
        put_ascii(f, "width\t");
        put_text(f, col);
        sprintf(buf, "\t%d\r\n", s->colwidth[c]);
        put_ascii(f, buf);
    }
    for (r = 0; r < SHEET_ROWS; r++)
    {
        if (!s->rows[r])
            continue;
        for (c = 0; c < SHEET_COLS; c++)
        {
            const CELL *cell = s->rows[r][c];
            const FORMAT *fm;
            const wchar_t *p;
            int first = 1;

            if (!cell)
                continue;
            fm = &cell->format;
            put_ascii(f, "cell\t");
            put_ref(f, r, c);
            put_ascii(f, "\t");
#define FLAG(text) do { if (!first) put_ascii(f, ","); put_ascii(f, text); first = 0; } while (0)
            if (fm->bold)
                FLAG("b");
            if (fm->italic)
                FLAG("i");
            if (fm->align == ALIGN_LEFT)
                FLAG("l");
            else if (fm->align == ALIGN_CENTER)
                FLAG("c");
            else if (fm->align == ALIGN_RIGHT)
                FLAG("r");
            if (fm->decimals >= 0)
            {
                sprintf(buf, "d%d", fm->decimals);
                FLAG(buf);
            }
            if (fm->percent)
                FLAG("p");
#undef FLAG
            put_ascii(f, "\t");
            for (p = cell->input ? cell->input : L""; *p; p++)
            {
                switch (*p)
                {
                case '\\': put_ascii(f, "\\\\"); break;
                case '\t': put_ascii(f, "\\t"); break;
                case '\n': put_ascii(f, "\\n"); break;
                case '\r': put_ascii(f, "\\r"); break;
                default:
                {
                    wchar_t one[3] = { *p, 0, 0 };
                    if (sizeof(wchar_t) == 2 && *p >= 0xD800 && *p < 0xDC00 && p[1])
                        one[1] = *++p;
                    put_text(f, one);
                    break;
                }
                }
            }
            put_ascii(f, "\r\n");
        }
    }
    return ferror(f) ? -1 : 0;
}

/* Splits line at its tabs: up to max fields, the last one taking the rest */
static int
split_tabs(wchar_t *line, wchar_t **fields, int max)
{
    int n = 0;
    fields[n++] = line;
    while (n < max)
    {
        wchar_t *tab = wcschr(fields[n - 1], '\t');
        if (!tab)
            break;
        *tab = 0;
        fields[n++] = tab + 1;
    }
    return n;
}

static void
parse_format(const wchar_t *text, FORMAT *fm)
{
    memset(fm, 0, sizeof(*fm));
    fm->decimals = DECIMALS_GENERAL;
    while (*text)
    {
        switch (*text)
        {
        case 'b': fm->bold = 1; break;
        case 'i': fm->italic = 1; break;
        case 'l': fm->align = ALIGN_LEFT; break;
        case 'c': fm->align = ALIGN_CENTER; break;
        case 'r': fm->align = ALIGN_RIGHT; break;
        case 'p': fm->percent = 1; break;
        case 'd':
        {
            int d = 0;
            while (text[1] >= '0' && text[1] <= '9')
                d = d * 10 + (*++text - '0');
            fm->decimals = (signed char)(d > DECIMALS_MAX ? DECIMALS_MAX : d);
            break;
        }
        }
        text++;
    }
}

static void
unescape(wchar_t *text)
{
    wchar_t *src, *dst;
    for (src = dst = text; *src; src++)
    {
        if (*src == '\\' && src[1])
        {
            src++;
            switch (*src)
            {
            case 't': *dst++ = '\t'; break;
            case 'n': *dst++ = '\n'; break;
            case 'r': *dst++ = '\r'; break;
            default: *dst++ = *src; break;
            }
        }
        else
        {
            *dst++ = *src;
        }
    }
    *dst = 0;
}

/* -1: not a file of this format, -2: out of memory */
int
sheet_load_native(SHEET *s, FILE *f)
{
    wchar_t *text = read_text(f), *pos, *line, *fields[4];
    int n, r, c;
    size_t headerlen = strlen(HEADER), i;

    if (!text)
        return -2;
    pos = text;
    line = next_line(&pos);
    for (i = 0; line && i < headerlen; i++)
    {
        if (line[i] != (wchar_t)HEADER[i])
            break;
    }
    if (!line || i < headerlen)
    {
        free(text);
        return -1;
    }

    while ((line = next_line(&pos)) != NULL)
    {
        n = split_tabs(line, fields, 4);
        if (n >= 3 && !wcscmp(fields[0], L"width"))
        {
            c = sheet_parse_col(fields[1], (int)wcslen(fields[1]));
            if (c >= 0)
                s->colwidth[c] = (int)wcstol(fields[2], NULL, 10);
        }
        else if (n >= 3 && !wcscmp(fields[0], L"cell") && sheet_parse_ref(fields[1], &r, &c))
        {
            CELLSNAP snap;
            snap.present = 1;
            parse_format(fields[2], &snap.format);
            snap.input = NULL;
            if (n == 4 && fields[3][0])
            {
                unescape(fields[3]);
                snap.input = fields[3];
            }
            sheet_unsnap(s, r, c, &snap);
        }
    }
    free(text);
    return 0;
}

/* CSV --------------------------------------------------------------------- */

int
sheet_save_csv(const SHEET *s, FILE *f)
{
    wchar_t text[SHEET_MAX_INPUT + 64];
    int rows, cols, r, c;

    sheet_extent(s, &rows, &cols);
    put_ascii(f, "\xEF\xBB\xBF");
    for (r = 0; r < rows; r++)
    {
        for (c = 0; c < cols; c++)
        {
            const CELL *cell = sheet_get(s, r, c);
            const wchar_t *p;
            size_t len;
            if (c)
                put_ascii(f, ",");
            if (!cell)
                continue;
            sheet_value_text(&cell->value, &cell->format, 15, text,
                             (int)(sizeof(text) / sizeof(text[0])));
            len = wcslen(text);
            if (wcspbrk(text, L",\"\r\n") || (len && (text[0] == ' ' || text[len - 1] == ' ')))
            {
                put_ascii(f, "\"");
                for (p = text; *p; p++)
                {
                    wchar_t one[2] = { *p, 0 };
                    if (*p == '"')
                        put_ascii(f, "\"");
                    put_text(f, one);
                }
                put_ascii(f, "\"");
            }
            else
            {
                put_text(f, text);
            }
        }
        put_ascii(f, "\r\n");
    }
    return ferror(f) ? -1 : 0;
}

/* -?digits,digits: a number with a decimal comma */
static void
decimal_comma(wchar_t *field)
{
    wchar_t *p = field, *comma = NULL;
    int before = 0, after = 0;
    if (*p == '-')
        p++;
    for (; *p; p++)
    {
        if (*p >= '0' && *p <= '9')
        {
            if (comma)
                after++;
            else
                before++;
        }
        else if (*p == ',' && !comma)
        {
            comma = p;
        }
        else
        {
            return;
        }
    }
    if (comma && before && after)
        *comma = '.';
}

int
sheet_load_csv(SHEET *s, FILE *f, int *truncated)
{
    wchar_t *text = read_text(f), *p, *field, *out;
    wchar_t sep = ',';
    int r = 0, c = 0, commas = 0, semicolons = 0, tabs = 0, quoted = 0;

    *truncated = 0;
    if (!text)
        return -2;

    /* the separator: the most frequent on the first line, out of quotes */
    for (p = text; *p && (quoted || (*p != '\n' && *p != '\r')); p++)
    {
        if (*p == '"')
            quoted = !quoted;
        else if (!quoted && *p == ',')
            commas++;
        else if (!quoted && *p == ';')
            semicolons++;
        else if (!quoted && *p == '\t')
            tabs++;
    }
    if (semicolons > commas && semicolons >= tabs)
        sep = ';';
    else if (tabs > commas && tabs > semicolons)
        sep = '\t';

    /* the fields are unquoted in place, one at a time */
    p = text;
    while (*p)
    {
        int endline = 0;
        field = out = p;
        if (*p == '"')
        {
            p++;
            for (;;)
            {
                if (!*p)
                    break;
                if (*p == '"')
                {
                    if (p[1] == '"')
                    {
                        *out++ = '"';
                        p += 2;
                        continue;
                    }
                    p++;
                    break;
                }
                *out++ = *p++;
            }
            /* anything up to the separator after the closing quote */
            while (*p && *p != sep && *p != '\n' && *p != '\r')
                *out++ = *p++;
        }
        else
        {
            while (*p && *p != sep && *p != '\n' && *p != '\r')
                *out++ = *p++;
        }
        if (*p == sep)
        {
            p++;
        }
        else if (*p)
        {
            endline = 1;
            if (*p == '\r' && p[1] == '\n')
                p++;
            p++;
        }
        else
        {
            endline = 1;
        }
        *out = 0;

        if (field[0])
        {
            if (sep == ';')
                decimal_comma(field);
            if (r < SHEET_ROWS && c < SHEET_COLS)
            {
                if (wcslen(field) > SHEET_MAX_INPUT)
                    field[SHEET_MAX_INPUT] = 0;
                sheet_set_input(s, r, c, field);
            }
            else
            {
                *truncated = 1;
            }
        }
        if (endline)
        {
            r++;
            c = 0;
        }
        else
        {
            c++;
        }
    }
    free(text);
    return 0;
}
