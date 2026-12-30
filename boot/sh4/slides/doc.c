/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: the slides and the presentation file
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * A presentation file (.slides) is a ZIP archive: presentation.txt, the
 * slides as UTF-8 lines, and its pictures, pictures/<n>.png or .jpg, the
 * files as they are (any program can take them out of it):
 *
 *   ReactOS Presentation 1
 *   picture 1 png 640 480 pictures/1.png
 *   slide
 *   layout content                 title, content or picture
 *   background FFFFFF              RRGGBB
 *   color auto                     or RRGGBB
 *   bullets 1
 *   title The title                \\ \t \n are escapes
 *   text A paragraph               one line each, a tab a level
 *   picture 1
 *   end
 *
 * The pictures stay on the card: those of the file are read from it when
 * a slide is drawn, those inserted since are kept in a temporary file
 * until the presentation is saved. A picture is never taken out of the
 * table: an undone deletion brings back a slide that names it.
 */

#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#define snprintf _snprintf
#endif
#include "docio.h"

#define MAGIC           "ReactOS Presentation 1"
#define MAGIC_PREFIX    "ReactOS Presentation "
#define TEXT_ENTRY      "presentation.txt"
#define MAX_ENTRY       (32 * 1024 * 1024)
#define MAX_SOURCE      (4 * 1024 * 1024)       /* bytes of a picture kept as it is */
#define PIECE           65536

/* UTF-8 ------------------------------------------------------------------ */

wchar_t *
utf8_to_wide(const char *s, size_t len)
{
    wchar_t *w = malloc((len + 1) * sizeof(wchar_t)), *o = w;
    size_t i = 0;

    if (!w)
        return NULL;
    while (i < len)
    {
        unsigned char c = (unsigned char)s[i];
        unsigned long cp;
        int more, k;
        if (c < 0x80)
        {
            cp = c;
            more = 0;
        }
        else if ((c & 0xE0) == 0xC0)
        {
            cp = c & 0x1F;
            more = 1;
        }
        else if ((c & 0xF0) == 0xE0)
        {
            cp = c & 0x0F;
            more = 2;
        }
        else if ((c & 0xF8) == 0xF0)
        {
            cp = c & 0x07;
            more = 3;
        }
        else
        {
            *o++ = 0xFFFD;
            i++;
            continue;
        }
        for (k = 1; k <= more; k++)
        {
            if (i + k >= len || ((unsigned char)s[i + k] & 0xC0) != 0x80)
                break;
            cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        }
        if (k <= more)
        {
            *o++ = 0xFFFD;
            i += k;
            continue;
        }
        i += more + 1;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000))
            cp = 0xFFFD;
        if (cp >= 0x10000 && sizeof(wchar_t) == 2)
        {
            cp -= 0x10000;
            *o++ = (wchar_t)(0xD800 + (cp >> 10));
            *o++ = (wchar_t)(0xDC00 + (cp & 0x3FF));
        }
        else
        {
            *o++ = (wchar_t)cp;
        }
    }
    *o = 0;
    return w;
}

char *
wide_to_utf8(const wchar_t *s)
{
    size_t n = wcslen(s), i;
    char *u = malloc(n * 4 + 1), *o = u;

    if (!u)
        return NULL;
    for (i = 0; i < n; i++)
    {
        unsigned long cp = (unsigned long)s[i];
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp < 0xDC00 && i + 1 < n &&
            (unsigned long)s[i + 1] >= 0xDC00 && (unsigned long)s[i + 1] < 0xE000)
        {
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned long)s[i + 1] - 0xDC00);
            i++;
        }
        else if (cp >= 0xD800 && cp < 0xE000)
        {
            cp = 0xFFFD;
        }
        if (cp < 0x80)
        {
            *o++ = (char)cp;
        }
        else if (cp < 0x800)
        {
            *o++ = (char)(0xC0 | (cp >> 6));
            *o++ = (char)(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            *o++ = (char)(0xE0 | (cp >> 12));
            *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
            *o++ = (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            *o++ = (char)(0xF0 | (cp >> 18));
            *o++ = (char)(0x80 | ((cp >> 12) & 0x3F));
            *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
            *o++ = (char)(0x80 | (cp & 0x3F));
        }
    }
    *o = 0;
    return u;
}

/* Files ------------------------------------------------------------------ */

FILE *
doc_open_path(const wchar_t *path, const char *mode)
{
#ifdef _WIN32
    wchar_t m[8];
    int i;
    for (i = 0; mode[i] && i < 7; i++)
        m[i] = (wchar_t)mode[i];
    m[i] = 0;
    return _wfopen(path, m);
#else
    char *p = wide_to_utf8(path);
    FILE *f = p ? fopen(p, mode) : NULL;
    free(p);
    return f;
#endif
}

void
doc_remove_path(const wchar_t *path)
{
#ifdef _WIN32
    DeleteFileW(path);
#else
    char *p = wide_to_utf8(path);
    if (p)
        remove(p);
    free(p);
#endif
}

int
doc_replace_path(const wchar_t *from, const wchar_t *to)
{
#ifdef _WIN32
    return MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) ? 0 : -1;
#else
    char *a = wide_to_utf8(from), *b = wide_to_utf8(to);
    int r = (a && b) ? rename(a, b) : -1;
    free(a);
    free(b);
    return r ? -1 : 0;
#endif
}

static FILE *
temp_open(DOC *d)
{
#ifdef _WIN32
    wchar_t dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    if (!n || n >= MAX_PATH || !GetTempFileNameW(dir, L"sld", 0, d->temppath))
        return NULL;
    return _wfopen(d->temppath, L"w+b");
#else
    d->temppath[0] = 0;
    return tmpfile();
#endif
}

FILE *
doc_scratch_file(wchar_t *path)
{
#ifdef _WIN32
    wchar_t dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    path[0] = 0;
    if (!n || n >= MAX_PATH || !GetTempFileNameW(dir, L"sld", 0, path))
        return NULL;
    return _wfopen(path, L"w+b");
#else
    path[0] = 0;
    return tmpfile();
#endif
}

/* The archive through a FILE (the "file name" given to minizip) */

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

void
doc_io_fill(zlib_filefunc64_def *io)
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

/* An entry of the archive, whole */
int
doc_read_entry(unzFile uf, const char *name, int casesens, unsigned char **data,
               size_t *length)
{
    unz_file_info64 info;
    unsigned char *p;
    size_t got = 0;

    *data = NULL;
    *length = 0;
    if (unzLocateFile(uf, name, casesens ? 1 : 2) != UNZ_OK ||
        unzGetCurrentFileInfo64(uf, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK)
    {
        return DOC_BADFILE;
    }
    if (info.uncompressed_size > MAX_ENTRY)
        return DOC_TOOLARGE;
    p = malloc((size_t)info.uncompressed_size + 1);
    if (!p)
        return DOC_NOMEMORY;
    if (unzOpenCurrentFile(uf) != UNZ_OK)
    {
        free(p);
        return DOC_BADFILE;
    }
    while (got < info.uncompressed_size)
    {
        size_t want = (size_t)info.uncompressed_size - got;
        int n = unzReadCurrentFile(uf, p + got, (unsigned)(want > PIECE ? PIECE : want));
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    if (unzCloseCurrentFile(uf) != UNZ_OK || got != info.uncompressed_size)
    {
        free(p);
        return DOC_BADFILE;
    }
    p[got] = 0;
    *data = p;
    *length = got;
    return DOC_OK;
}

int
doc_write_entry(zipFile zf, const char *name, const void *data, size_t length, int compress)
{
    zip_fileinfo zi;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    const unsigned char *p = data;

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
    if (zipOpenNewFileInZip(zf, name, &zi, NULL, 0, NULL, 0, NULL, compress ? Z_DEFLATED : 0,
                            compress ? Z_DEFAULT_COMPRESSION : 0) != ZIP_OK)
    {
        return -1;
    }
    while (length)
    {
        unsigned n = length > PIECE ? PIECE : (unsigned)length;
        if (zipWriteInFileInZip(zf, p, n) != ZIP_OK)
        {
            zipCloseFileInZip(zf);
            return -1;
        }
        p += n;
        length -= n;
    }
    return zipCloseFileInZip(zf) == ZIP_OK ? 0 : -1;
}

/* Slides ----------------------------------------------------------------- */

void
slide_init(SLIDE *s)
{
    memset(s, 0, sizeof(*s));
    s->layout = LAYOUT_CONTENT;
    s->background = 0xFFFFFF;
    s->color = SLIDE_AUTO_COLOR;
    s->bullets = 1;
    s->picture = -1;
}

void
slide_free(SLIDE *s)
{
    free(s->title);
    free(s->text);
    s->title = s->text = NULL;
}

static wchar_t *
wdup(const wchar_t *s)
{
    size_t n;
    wchar_t *d;
    if (!s || !*s)
        return NULL;
    n = (wcslen(s) + 1) * sizeof(wchar_t);
    d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

int
slide_copy(SLIDE *to, const SLIDE *from)
{
    *to = *from;
    to->title = wdup(from->title);
    to->text = wdup(from->text);
    if ((from->title && *from->title && !to->title) || (from->text && *from->text && !to->text))
    {
        slide_free(to);
        return -1;
    }
    return 0;
}

const wchar_t *
slide_title(const SLIDE *s)
{
    return s->title ? s->title : L"";
}

const wchar_t *
slide_text(const SLIDE *s)
{
    return s->text ? s->text : L"";
}

/* Without the CR of CR LF, and a title without line breaks */
static int
set_string(wchar_t **field, const wchar_t *value, size_t max, int oneline)
{
    size_t n = value ? wcslen(value) : 0, i, o = 0;
    wchar_t *s;

    if (n > max)
        n = max;
    if (!n)
    {
        free(*field);
        *field = NULL;
        return 0;
    }
    s = malloc((n + 1) * sizeof(wchar_t));
    if (!s)
        return -1;
    for (i = 0; i < n; i++)
    {
        wchar_t c = value[i];
        if (c == '\r')
            continue;
        if (c == '\n' && oneline)
            c = ' ';
        s[o++] = c;
    }
    s[o] = 0;
    free(*field);
    *field = o ? s : NULL;
    if (!o)
        free(s);
    return 0;
}

int
slide_set_title(SLIDE *s, const wchar_t *title)
{
    return set_string(&s->title, title, MAX_TITLE, 1);
}

int
slide_set_text(SLIDE *s, const wchar_t *text)
{
    return set_string(&s->text, text, MAX_TEXT, 0);
}

unsigned long
slide_text_color(const SLIDE *s)
{
    unsigned long bg = s->background;
    unsigned r = bg & 0xFF, g = (bg >> 8) & 0xFF, b = (bg >> 16) & 0xFF;

    if (s->color != SLIDE_AUTO_COLOR)
        return s->color;
    return (r * 299 + g * 587 + b * 114) / 1000 >= 140 ? 0x000000 : 0xFFFFFF;
}

static const int content_sizes[MAX_LEVEL + 1] = { 26, 22, 20, 18, 16 };
static const int subtitle_sizes[MAX_LEVEL + 1] = { 24, 22, 20, 18, 16 };

static void
set_box(SLIDE_BOX *r, int l, int t, int rr, int b)
{
    r->left = l;
    r->top = t;
    r->right = rr;
    r->bottom = b;
}

void
slide_layout(const SLIDE *s, SLIDE_BOXES *b)
{
    int pic = s->picture >= 0, text = slide_text(s)[0] != 0;

    memset(b, 0, sizeof(*b));
    b->text_sizes = content_sizes;
    b->show_text = 1;
    switch (s->layout)
    {
    case LAYOUT_TITLE:
        b->title_valign = 2;
        b->title_center = 1;
        b->text_center = 1;
        b->title_size = 44;
        b->text_sizes = subtitle_sizes;
        if (pic)
        {
            set_box(&b->picture, 160, 28, 480, 196);
            set_box(&b->title, 48, 204, 592, 300);
            set_box(&b->text, 64, 312, 576, 452);
        }
        else
        {
            set_box(&b->title, 48, 90, 592, 250);
            set_box(&b->text, 64, 266, 576, 440);
        }
        break;
    case LAYOUT_PICTURE:
        b->title_valign = 1;
        b->title_center = 1;
        b->title_size = 24;
        b->grow = 1;
        b->show_text = 0;
        if (slide_title(s)[0])
            set_box(&b->picture, 16, 16, 624, 410);
        else
            set_box(&b->picture, 0, 0, SLIDE_W, SLIDE_H);
        set_box(&b->title, 16, 416, 624, 472);
        break;
    default:
        b->title_valign = 1;
        b->title_size = 34;
        b->text_bullets = s->bullets;
        b->rule = slide_title(s)[0] != 0;
        set_box(&b->title, 32, 18, 608, 94);
        if (pic && text)
        {
            set_box(&b->text, 40, 116, 336, 460);
            set_box(&b->picture, 352, 116, 608, 460);
        }
        else
        {
            set_box(&b->text, 40, 116, 600, 460);
            set_box(&b->picture, 40, 116, 600, 460);
        }
        break;
    }
}

/* The document ----------------------------------------------------------- */

void
doc_init(DOC *d)
{
    memset(d, 0, sizeof(*d));
}

void
doc_free(DOC *d)
{
    int i;
    for (i = 0; i < d->count; i++)
        slide_free(&d->slides[i]);
    free(d->slides);
    free(d->pictures);
    if (d->temp)
    {
        fclose(d->temp);
        if (d->temppath[0])
            doc_remove_path(d->temppath);
    }
    doc_init(d);
}

int
doc_insert(DOC *d, int at, const SLIDE *like)
{
    SLIDE s;

    if (d->count >= MAX_SLIDES)
        return -1;
    if (d->count == d->cap)
    {
        int cap = d->cap ? d->cap * 2 : 16;
        SLIDE *p = realloc(d->slides, cap * sizeof(*p));
        if (!p)
            return -1;
        d->slides = p;
        d->cap = cap;
    }
    if (like)
    {
        if (slide_copy(&s, like))
            return -1;
    }
    else
    {
        slide_init(&s);
    }
    if (at < 0 || at > d->count)
        at = d->count;
    memmove(d->slides + at + 1, d->slides + at, (d->count - at) * sizeof(SLIDE));
    d->slides[at] = s;
    d->count++;
    return at;
}

void
doc_delete(DOC *d, int at)
{
    if (at < 0 || at >= d->count)
        return;
    slide_free(&d->slides[at]);
    memmove(d->slides + at, d->slides + at + 1, (d->count - at - 1) * sizeof(SLIDE));
    d->count--;
}

void
doc_move(DOC *d, int from, int to)
{
    SLIDE s;
    if (from < 0 || from >= d->count || to < 0 || to >= d->count || from == to)
        return;
    s = d->slides[from];
    if (from < to)
        memmove(d->slides + from, d->slides + from + 1, (to - from) * sizeof(SLIDE));
    else
        memmove(d->slides + to + 1, d->slides + to, (from - to) * sizeof(SLIDE));
    d->slides[to] = s;
}

static int
add_picture_entry(DOC *d, const PICTURE *p)
{
    if (d->npictures == d->piccap)
    {
        int cap = d->piccap ? d->piccap * 2 : 16;
        PICTURE *n = realloc(d->pictures, cap * sizeof(*n));
        if (!n)
            return -1;
        d->pictures = n;
        d->piccap = cap;
    }
    d->pictures[d->npictures] = *p;
    return d->npictures++;
}

/* Pictures --------------------------------------------------------------- */

int
doc_picture_data(DOC *d, int picture, unsigned char **data, size_t *length)
{
    PICTURE *p;
    FILE *f;
    unzFile uf;
    zlib_filefunc64_def io;
    int result;

    *data = NULL;
    *length = 0;
    if (picture < 0 || picture >= d->npictures)
        return DOC_BADFILE;
    p = &d->pictures[picture];
    if (p->in_temp)
    {
        unsigned char *b;
        if (!d->temp)
            return DOC_BADFILE;
        b = malloc(p->length ? (size_t)p->length : 1);
        if (!b)
            return DOC_NOMEMORY;
        if (fseek(d->temp, p->offset, SEEK_SET) ||
            fread(b, 1, (size_t)p->length, d->temp) != (size_t)p->length)
        {
            free(b);
            return DOC_BADFILE;
        }
        *data = b;
        *length = (size_t)p->length;
        return DOC_OK;
    }
    if (!d->path[0])
        return DOC_BADFILE;
    f = doc_open_path(d->path, "rb");
    if (!f)
        return DOC_CANNOTOPEN;
    doc_io_fill(&io);
    uf = unzOpen2_64(f, &io);
    if (!uf)
    {
        fclose(f);
        return DOC_BADFILE;
    }
    result = doc_read_entry(uf, p->name, 1, data, length);
    unzClose(uf);
    fclose(f);
    return result;
}

/* Bytes put at the end of the temporary file: their offset, or -1 */
static long
temp_append(DOC *d, const unsigned char *data, size_t length)
{
    long at;

    if (!d->temp)
    {
        d->temp = temp_open(d);
        d->templen = 0;
        if (!d->temp)
            return -1;
    }
    at = d->templen;
    if (fseek(d->temp, at, SEEK_SET) || fwrite(data, 1, length, d->temp) != length ||
        fflush(d->temp))
    {
        return -1;
    }
    d->templen += (long)length;
    return at;
}

static int
pic_error(int result)
{
    return result == PICERR_MEMORY ? DOC_NOMEMORY :
           result == PICERR_TOOLARGE ? DOC_TOOLARGE : DOC_BADPICTURE;
}

int
doc_add_picture(DOC *d, const wchar_t *path)
{
    FILE *f = doc_open_path(path, "rb");
    int result;

    if (!f)
        return DOC_CANNOTOPEN;
    result = doc_add_picture_file(d, f);
    fclose(f);
    return result;
}

int
doc_add_picture_file(DOC *d, FILE *f)
{
    PICSRC src;
    PICOUT out;
    PICTURE pic;
    unsigned char *data = NULL;
    size_t length = 0;
    int type, w, h, result;
    long at, size = 0;

    picsrc_file(&src, f);
    result = pic_probe(&src, &type, &w, &h);
    if (!result && (fseek(f, 0, SEEK_END) || (size = ftell(f)) <= 0 || fseek(f, 0, SEEK_SET)))
        result = PICERR_FORMAT;
    if (result)
        return pic_error(result);
    memset(&out, 0, sizeof(out));
    if ((type == PIC_PNG || type == PIC_JPEG) && w <= PICTURE_MAX_W && h <= PICTURE_MAX_H &&
        size <= MAX_SOURCE)
    {
        /* kept as it is, once it is known to decode */
        static unsigned char check[64 * 64 * 3];
        pic_fit(w, h, 64, 64, 0, &out.width, &out.height);
        out.format = PICOUT_BGR;
        out.bits = check;
        out.stride = (long)out.width * 3;
        result = pic_decode(&src, &out);
        if (!result)
        {
            data = malloc((size_t)size);
            if (!data)
                result = PICERR_MEMORY;
            else if (fseek(f, 0, SEEK_SET) || fread(data, 1, (size_t)size, f) != (size_t)size)
                result = PICERR_FORMAT;
            length = (size_t)size;
        }
    }
    else
    {
        /* made the size it is shown at most, then a PNG */
        type = PIC_PNG;
        pic_fit(w, h, PICTURE_MAX_W, PICTURE_MAX_H, 0, &out.width, &out.height);
        out.format = PICOUT_RGBA;
        out.stride = (long)out.width * 4;
        out.bits = malloc((size_t)out.stride * out.height);
        if (!out.bits)
        {
            result = PICERR_MEMORY;
        }
        else
        {
            result = pic_decode(&src, &out);
            if (!result)
                result = pic_encode_png(out.bits, out.width, out.height, out.alpha, &data, &length);
            free(out.bits);
        }
        w = out.width;
        h = out.height;
    }
    if (result)
    {
        free(data);
        return pic_error(result);
    }

    at = temp_append(d, data, length);
    free(data);
    if (at < 0)
        return DOC_CANNOTWRITE;
    memset(&pic, 0, sizeof(pic));
    pic.type = type;
    pic.width = w;
    pic.height = h;
    pic.in_temp = 1;
    pic.offset = at;
    pic.length = (long)length;
    result = add_picture_entry(d, &pic);
    return result < 0 ? DOC_NOMEMORY : result;
}

/* Reading ---------------------------------------------------------------- */

static const char *layout_names[LAYOUT_COUNT] = { "title", "content", "picture" };

/* The text of an escaped value: \\ \t \n */
static wchar_t *
unescape(const char *s, size_t len)
{
    char *u = malloc(len + 1);
    size_t i, o = 0;
    wchar_t *w;

    if (!u)
        return NULL;
    for (i = 0; i < len; i++)
    {
        if (s[i] == '\\' && i + 1 < len)
        {
            i++;
            u[o++] = s[i] == 't' ? '\t' : s[i] == 'n' ? '\n' : s[i];
        }
        else
        {
            u[o++] = s[i];
        }
    }
    w = utf8_to_wide(u, o);
    free(u);
    return w;
}

static int
parse_color(const char *s, unsigned long *color)
{
    unsigned long v = 0;
    int i;
    for (i = 0; i < 6; i++)
    {
        char c = s[i];
        int x = (c >= '0' && c <= '9') ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10 :
                (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
        if (x < 0)
            return -1;
        v = (v << 4) | (unsigned long)x;
    }
    /* RRGGBB to a COLORREF */
    *color = ((v >> 16) & 0xFF) | (v & 0xFF00) | ((v & 0xFF) << 16);
    return 0;
}

/* Text appended to a wide string, with a \n before it unless first */
static int
append_line(wchar_t **text, const wchar_t *line)
{
    size_t a = *text ? wcslen(*text) : 0, b = wcslen(line);
    wchar_t *n;
    if (a + b + 2 > MAX_TEXT + 1)
        return 0;
    n = realloc(*text, (a + b + 2) * sizeof(wchar_t));
    if (!n)
        return -1;
    if (*text)
        n[a++] = '\n';
    memcpy(n + a, line, (b + 1) * sizeof(wchar_t));
    *text = n;
    return 0;
}

static int
parse(DOC *d, unzFile uf, char *text, size_t len)
{
    char *line = text, *end = text + len;
    long *ids = NULL;
    int nids = 0, first = 1, inslide = 0, result = DOC_OK;
    SLIDE s;

    slide_init(&s);
    while (line < end && result == DOC_OK)
    {
        char *nl = memchr(line, '\n', (size_t)(end - line)), *next, *value;
        size_t n, klen, vlen;
        if (!nl)
            nl = end;
        next = nl + 1;
        n = (size_t)(nl - line);
        if (n && line[n - 1] == '\r')
            n--;
        line[n] = 0;
        if (first)
        {
            first = 0;
            if (n >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
                (unsigned char)line[2] == 0xBF)
            {
                line += 3;
            }
            if (strncmp(line, MAGIC_PREFIX, strlen(MAGIC_PREFIX)))
            {
                result = DOC_BADFILE;
                break;
            }
            line = next;
            continue;
        }
        value = strchr(line, ' ');
        klen = value ? (size_t)(value - line) : strlen(line);
        if (value)
            value++;
        else
            value = line + klen;
        vlen = strlen(value);

#define KEY(k) (klen == sizeof(k) - 1 && !memcmp(line, k, klen))
        if (!inslide)
        {
            if (KEY("slide"))
            {
                slide_free(&s);
                slide_init(&s);
                inslide = 1;
            }
            else if (KEY("picture"))
            {
                PICTURE p;
                char type[8], name[64];
                long id;
                int w, h;
                long *nids_p;
                memset(&p, 0, sizeof(p));
                if (sscanf(value, "%ld %7s %d %d %63s", &id, type, &w, &h, name) != 5 ||
                    w <= 0 || h <= 0 || strlen(name) >= sizeof(p.name))
                {
                    result = DOC_BADFILE;
                    break;
                }
                p.type = !strcmp(type, "jpg") ? PIC_JPEG : PIC_PNG;
                p.width = w;
                p.height = h;
                strcpy(p.name, name);
                if (unzLocateFile(uf, name, 1) != UNZ_OK)
                {
                    result = DOC_BADFILE;
                    break;
                }
                nids_p = realloc(ids, (nids + 1) * sizeof(long));
                if (!nids_p || add_picture_entry(d, &p) < 0)
                {
                    if (nids_p)
                        ids = nids_p;
                    result = DOC_NOMEMORY;
                    break;
                }
                ids = nids_p;
                ids[nids++] = id;
            }
        }
        else if (KEY("end"))
        {
            if (doc_insert(d, d->count, &s) < 0)
                result = d->count >= MAX_SLIDES ? DOC_TOOLARGE : DOC_NOMEMORY;
            slide_free(&s);
            slide_init(&s);
            inslide = 0;
        }
        else if (KEY("layout"))
        {
            int i;
            for (i = 0; i < LAYOUT_COUNT; i++)
            {
                if (!strcmp(value, layout_names[i]))
                    s.layout = i;
            }
        }
        else if (KEY("background"))
        {
            parse_color(value, &s.background);
        }
        else if (KEY("color"))
        {
            if (!strcmp(value, "auto") || parse_color(value, &s.color))
                s.color = SLIDE_AUTO_COLOR;
        }
        else if (KEY("bullets"))
        {
            s.bullets = atoi(value) != 0;
        }
        else if (KEY("title"))
        {
            wchar_t *w = unescape(value, vlen);
            if (!w || slide_set_title(&s, w))
                result = DOC_NOMEMORY;
            free(w);
        }
        else if (KEY("text"))
        {
            wchar_t *w = unescape(value, vlen);
            if (!w || append_line(&s.text, w))
                result = DOC_NOMEMORY;
            free(w);
        }
        else if (KEY("picture"))
        {
            long id = atol(value);
            int i;
            s.picture = -1;
            for (i = 0; i < nids; i++)
            {
                if (ids[i] == id)
                    s.picture = i;
            }
        }
#undef KEY
        line = next;
    }
    if (first && result == DOC_OK)
        result = DOC_BADFILE;
    slide_free(&s);
    free(ids);
    return result;
}

int
doc_load(DOC *d, const wchar_t *path)
{
    DOC n;
    FILE *f = doc_open_path(path, "rb");
    unzFile uf;
    zlib_filefunc64_def io;
    unsigned char *text;
    size_t len;
    int result;

    if (!f)
        return DOC_CANNOTOPEN;
    doc_io_fill(&io);
    uf = unzOpen2_64(f, &io);
    if (!uf)
    {
        fclose(f);
        return DOC_BADFILE;
    }
    doc_init(&n);
    result = doc_read_entry(uf, TEXT_ENTRY, 1, &text, &len);
    if (result == DOC_OK)
    {
        result = parse(&n, uf, (char *)text, len);
        free(text);
    }
    unzClose(uf);
    fclose(f);
    if (result == DOC_OK && n.count == 0)
        result = doc_insert(&n, 0, NULL) < 0 ? DOC_NOMEMORY : DOC_OK;
    if (result != DOC_OK)
    {
        doc_free(&n);
        return result;
    }
    wcsncpy(n.path, path, 259);
    n.path[259] = 0;
    doc_free(d);
    *d = n;
    return DOC_OK;
}

/* Writing ---------------------------------------------------------------- */

typedef struct TBUF
{
    char *s;
    size_t len, cap;
    int err;
} TBUF;

static void
tb_put(TBUF *b, const char *s, size_t n)
{
    if (b->err)
        return;
    if (b->len + n + 1 > b->cap)
    {
        size_t cap = b->cap ? b->cap : 4096;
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
tb_str(TBUF *b, const char *s)
{
    tb_put(b, s, strlen(s));
}

static void
tb_escaped(TBUF *b, const wchar_t *s, size_t n)
{
    wchar_t *w = malloc((n + 1) * sizeof(wchar_t));
    char *u;
    size_t i;
    if (!w)
    {
        b->err = 1;
        return;
    }
    memcpy(w, s, n * sizeof(wchar_t));
    w[n] = 0;
    u = wide_to_utf8(w);
    free(w);
    if (!u)
    {
        b->err = 1;
        return;
    }
    for (i = 0; u[i]; i++)
    {
        if (u[i] == '\\')
            tb_str(b, "\\\\");
        else if (u[i] == '\t')
            tb_str(b, "\\t");
        else if (u[i] == '\n')
            tb_str(b, "\\n");
        else if (u[i] != '\r')
            tb_put(b, u + i, 1);
    }
    free(u);
}

static void
tb_color(TBUF *b, const char *key, unsigned long c)
{
    char line[32];
    snprintf(line, sizeof(line), "%s %02lX%02lX%02lX\n", key, c & 0xFF, (c >> 8) & 0xFF,
             (c >> 16) & 0xFF);
    line[sizeof(line) - 1] = 0;
    tb_str(b, line);
}

static void
entry_name(const DOC *d, int i, char *name, size_t size)
{
    snprintf(name, size, "pictures/%d.%s", i + 1, d->pictures[i].type == PIC_JPEG ? "jpg" : "png");
    name[size - 1] = 0;
}

int
doc_save(DOC *d, const wchar_t *path)
{
    wchar_t tmp[270];
    char *used = NULL, line[128], name[32];
    TBUF t;
    FILE *f;
    zipFile zf;
    zlib_filefunc64_def io;
    int i, result = DOC_OK;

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
    /* a picture of the old file no slide shows: to the temporary file,
       for an undo, before that file is gone */
    for (i = 0; i < d->npictures; i++)
    {
        if (!used[i] && !d->pictures[i].in_temp && d->pictures[i].name[0])
        {
            unsigned char *data;
            size_t length;
            long at;
            if (doc_picture_data(d, i, &data, &length) == DOC_OK)
            {
                at = temp_append(d, data, length);
                free(data);
                if (at >= 0)
                {
                    d->pictures[i].in_temp = 1;
                    d->pictures[i].offset = at;
                    d->pictures[i].length = (long)length;
                }
            }
        }
    }

    /* the text */
    memset(&t, 0, sizeof(t));
    tb_str(&t, MAGIC "\n");
    for (i = 0; i < d->npictures; i++)
    {
        if (!used[i])
            continue;
        entry_name(d, i, name, sizeof(name));
        snprintf(line, sizeof(line), "picture %d %s %d %d %s\n", i + 1,
                 d->pictures[i].type == PIC_JPEG ? "jpg" : "png", d->pictures[i].width,
                 d->pictures[i].height, name);
        line[sizeof(line) - 1] = 0;
        tb_str(&t, line);
    }
    for (i = 0; i < d->count; i++)
    {
        const SLIDE *s = &d->slides[i];
        const wchar_t *p = slide_text(s);
        tb_str(&t, "slide\nlayout ");
        tb_str(&t, layout_names[s->layout >= 0 && s->layout < LAYOUT_COUNT ? s->layout : 1]);
        tb_str(&t, "\n");
        tb_color(&t, "background", s->background);
        if (s->color == SLIDE_AUTO_COLOR)
            tb_str(&t, "color auto\n");
        else
            tb_color(&t, "color", s->color);
        tb_str(&t, s->bullets ? "bullets 1\n" : "bullets 0\n");
        if (s->title)
        {
            tb_str(&t, "title ");
            tb_escaped(&t, s->title, wcslen(s->title));
            tb_str(&t, "\n");
        }
        if (s->text)
        {
            for (;;)
            {
                const wchar_t *nl = wcschr(p, '\n');
                size_t n = nl ? (size_t)(nl - p) : wcslen(p);
                tb_str(&t, "text ");
                tb_escaped(&t, p, n);
                tb_str(&t, "\n");
                if (!nl)
                    break;
                p = nl + 1;
            }
        }
        if (s->picture >= 0 && s->picture < d->npictures)
        {
            snprintf(line, sizeof(line), "picture %d\n", s->picture + 1);
            line[sizeof(line) - 1] = 0;
            tb_str(&t, line);
        }
        tb_str(&t, "end\n");
    }
    if (t.err)
    {
        free(t.s);
        free(used);
        return DOC_NOMEMORY;
    }

    /* the archive, written beside the file and then put in its place */
    wcscpy(tmp, path);
    wcscat(tmp, L".tmp");
    f = doc_open_path(tmp, "wb");
    if (!f)
    {
        free(t.s);
        free(used);
        return DOC_CANNOTWRITE;
    }
    doc_io_fill(&io);
    zf = zipOpen2_64(f, APPEND_STATUS_CREATE, NULL, &io);
    if (!zf)
        result = DOC_CANNOTWRITE;
    if (result == DOC_OK && doc_write_entry(zf, TEXT_ENTRY, t.s, t.len, 1))
        result = DOC_CANNOTWRITE;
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
        entry_name(d, i, name, sizeof(name));
        /* a PNG or JPEG is compressed already */
        if (doc_write_entry(zf, name, data, length, 0))
            result = DOC_CANNOTWRITE;
        free(data);
    }
    if (zf && zipClose(zf, NULL) != ZIP_OK && result == DOC_OK)
        result = DOC_CANNOTWRITE;
    if (fclose(f) && result == DOC_OK)
        result = DOC_CANNOTWRITE;
    free(t.s);
    if (result == DOC_OK && doc_replace_path(tmp, path))
        result = DOC_CANNOTWRITE;
    if (result != DOC_OK)
    {
        doc_remove_path(tmp);
        free(used);
        return result;
    }

    /* the pictures shown are in the new file now */
    for (i = 0; i < d->npictures; i++)
    {
        if (!used[i])
            continue;
        entry_name(d, i, d->pictures[i].name, sizeof(d->pictures[i].name));
        d->pictures[i].in_temp = 0;
    }
    for (i = 0; i < d->npictures; i++)
    {
        /* a picture left in the old file only cannot be read any more */
        if (!used[i] && !d->pictures[i].in_temp)
            d->pictures[i].name[0] = 0;
    }
    wcsncpy(d->path, path, 259);
    d->path[259] = 0;
    free(used);
    return DOC_OK;
}
