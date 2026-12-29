/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: PNG, JPEG and BMP pictures read, PNG written
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * A picture is read row by row and each row goes at once to the scaler,
 * which averages the rows and columns of the picture into the size asked
 * for: a picture larger than the memory (a photo of a camera is 40 MB of
 * pixels) is read in a few rows of it. A JPEG is decoded already smaller
 * by libjpeg (1/2, 1/4 or 1/8, from its DCT). An interlaced PNG is the one
 * that needs the whole picture in memory, up to MAX_INTERLACED pixels.
 *
 * PNG is read here (with zlib's inflate), not by libpng.dll: that one has
 * no row by row reading. JPEG is libjpeg.dll's, its errors a longjmp.
 */

#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include "zlib.h"
#include "slides.h"
#include <jpeglib.h>

#define MAX_SIDE        16384                   /* pixels of a side read */
#define MAX_INTERLACED  (1536 * 1024)           /* pixels of an interlaced PNG */
#define MAX_SPAN        60000                   /* pixels averaged into one */
#define IO_CHUNK        4096

/* The source ------------------------------------------------------------ */

void
picsrc_file(PICSRC *src, FILE *f)
{
    memset(src, 0, sizeof(*src));
    src->f = f;
    src->base = ftell(f);
    if (src->base < 0)
        src->base = 0;
}

void
picsrc_memory(PICSRC *src, const unsigned char *data, size_t len)
{
    memset(src, 0, sizeof(*src));
    src->mem = data;
    src->len = len;
}

static size_t
src_read(PICSRC *s, void *buf, size_t n)
{
    if (s->f)
        return fread(buf, 1, n, s->f);
    if (n > s->len - s->pos)
        n = s->len - s->pos;
    memcpy(buf, s->mem + s->pos, n);
    s->pos += n;
    return n;
}

static int
src_seek(PICSRC *s, unsigned long pos)
{
    if (s->f)
        return fseek(s->f, s->base + (long)pos, SEEK_SET) ? -1 : 0;
    if (pos > s->len)
        return -1;
    s->pos = pos;
    return 0;
}

static int
src_skip(PICSRC *s, unsigned long n)
{
    if (s->f)
        return fseek(s->f, (long)n, SEEK_CUR) ? -1 : 0;
    if (n > s->len - s->pos)
        return -1;
    s->pos += n;
    return 0;
}

static unsigned long
be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | p[3];
}

static unsigned long
le32(const unsigned char *p)
{
    return ((unsigned long)p[3] << 24) | ((unsigned long)p[2] << 16) |
           ((unsigned long)p[1] << 8) | p[0];
}

static unsigned
le16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

/* The scaler ------------------------------------------------------------ */

/* Each pixel of the output is the average of the pixels of the source it
   covers, their colors weighted by their alpha. A larger output repeats
   the pixels. */
typedef struct SCALER
{
    PICOUT *out;
    int sw, sh, dw, dh;
    int hgrow;                  /* dw > sw */
    int srcy, cury;
    unsigned long *x0;          /* dw + 1: the first source column of each */
    unsigned long *acc;         /* dw * 4: the sums of r*a, g*a, b*a and a */
    unsigned long *cnt;         /* dw: the pixels in them */
    unsigned bb, bg, br;        /* the background */
} SCALER;

static void
scaler_free(SCALER *s)
{
    if (!s)
        return;
    free(s->x0);
    free(s->acc);
    free(s->cnt);
    free(s);
}

static int
scaler_new(PICOUT *out, int sw, int sh, SCALER **result)
{
    SCALER *s;
    unsigned long spanx, spany;
    int x;

    *result = NULL;
    if (sw <= 0 || sh <= 0 || out->width <= 0 || out->height <= 0)
        return PICERR_FORMAT;
    spanx = ((unsigned long)sw + out->width - 1) / out->width;
    spany = ((unsigned long)sh + out->height - 1) / out->height;
    if (spanx * spany > MAX_SPAN)
        return PICERR_TOOLARGE;
    s = calloc(1, sizeof(*s));
    if (!s)
        return PICERR_MEMORY;
    s->out = out;
    s->sw = sw;
    s->sh = sh;
    s->dw = out->width;
    s->dh = out->height;
    s->hgrow = s->dw > sw;
    s->cury = 0;
    s->x0 = malloc((s->dw + 1) * sizeof(*s->x0));
    s->acc = calloc((size_t)s->dw * 4, sizeof(*s->acc));
    s->cnt = calloc(s->dw, sizeof(*s->cnt));
    if (!s->x0 || !s->acc || !s->cnt)
    {
        scaler_free(s);
        return PICERR_MEMORY;
    }
    for (x = 0; x <= s->dw; x++)
        s->x0[x] = (unsigned long)(((unsigned long long)x * sw) / s->dw);
    s->br = out->background & 0xFF;
    s->bg = (out->background >> 8) & 0xFF;
    s->bb = (out->background >> 16) & 0xFF;
    out->alpha = 0;
    *result = s;
    return 0;
}

static void
scaler_add(SCALER *s, const unsigned char *rgba)
{
    unsigned long *acc = s->acc;
    int x;

    for (x = 0; x < s->dw; x++, acc += 4)
    {
        unsigned long i = s->x0[x], end = s->hgrow ? i + 1 : s->x0[x + 1];
        const unsigned char *p = rgba + i * 4;
        for (; i < end; i++, p += 4)
        {
            unsigned a = p[3];
            if (a == 255)
            {
                acc[0] += p[0] * 255u;
                acc[1] += p[1] * 255u;
                acc[2] += p[2] * 255u;
            }
            else
            {
                acc[0] += p[0] * a;
                acc[1] += p[1] * a;
                acc[2] += p[2] * a;
                s->out->alpha = 1;
            }
            acc[3] += a;
        }
        s->cnt[x] += end - s->x0[x];
    }
}

static void
scaler_put(SCALER *s, int dy)
{
    unsigned char *o = s->out->bits + (long)dy * s->out->stride;
    const unsigned long *acc = s->acc;
    int x;

    for (x = 0; x < s->dw; x++, acc += 4)
    {
        unsigned long n = s->cnt[x], a = acc[3];
        if (s->out->format == PICOUT_RGBA)
        {
            o[3] = (unsigned char)((a + n / 2) / n);
            if (a)
            {
                o[0] = (unsigned char)((acc[0] + a / 2) / a);
                o[1] = (unsigned char)((acc[1] + a / 2) / a);
                o[2] = (unsigned char)((acc[2] + a / 2) / a);
            }
            else
            {
                o[0] = o[1] = o[2] = 0;
            }
            o += 4;
        }
        else
        {
            unsigned long d = 255 * n, rest = d - a;
            o[0] = (unsigned char)((acc[2] + s->bb * rest + d / 2) / d);
            o[1] = (unsigned char)((acc[1] + s->bg * rest + d / 2) / d);
            o[2] = (unsigned char)((acc[0] + s->br * rest + d / 2) / d);
            o += 3;
        }
    }
}

static void
scaler_clear(SCALER *s)
{
    memset(s->acc, 0, (size_t)s->dw * 4 * sizeof(*s->acc));
    memset(s->cnt, 0, (size_t)s->dw * sizeof(*s->cnt));
}

/* The next row of the source, from the top */
static void
scaler_row(SCALER *s, const unsigned char *rgba)
{
    int y = s->srcy++;

    if (y >= s->sh)
        return;
    if (s->dh <= s->sh)
    {
        int dy = (int)(((unsigned long long)y * s->dh) / s->sh);
        if (dy != s->cury)
        {
            scaler_put(s, s->cury);
            scaler_clear(s);
            s->cury = dy;
        }
        scaler_add(s, rgba);
        if (y == s->sh - 1)
            scaler_put(s, s->cury);
    }
    else
    {
        /* the output rows whose source row is this one */
        int first = (int)(((unsigned long long)y * s->dh + s->sh - 1) / s->sh);
        int end = (int)(((unsigned long long)(y + 1) * s->dh + s->sh - 1) / s->sh);
        scaler_clear(s);
        scaler_add(s, rgba);
        for (; first < end && first < s->dh; first++)
            scaler_put(s, first);
    }
}

static int
scaler_done(const SCALER *s)
{
    return s->srcy >= s->sh;
}

/* PNG ------------------------------------------------------------------- */

static const unsigned char png_signature[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };

static const int adam7_x0[7] = { 0, 4, 0, 2, 0, 1, 0 };
static const int adam7_y0[7] = { 0, 0, 4, 0, 2, 0, 1 };
static const int adam7_dx[7] = { 8, 8, 4, 4, 2, 2, 1 };
static const int adam7_dy[7] = { 8, 8, 8, 4, 4, 2, 2 };

typedef struct PNGDEC
{
    int w, h, depth, ctype, interlace;
    int channels, bpp;          /* bytes of a pixel for the filters, at least 1 */
    unsigned char pal[256 * 4];
    int npal;
    int trns;
    unsigned trnsv[3];
    z_stream z;
    int zinit, zend;
    unsigned char *cur, *prev;  /* the filter byte, then the row */
    size_t rowbytes, pos;
    int pass, passrow, passw, passh;
    unsigned char *rgba;        /* a row of the picture */
    unsigned char *full;        /* interlaced: the whole picture */
    SCALER *sc;
    int done;
} PNGDEC;

static int
png_header(PICSRC *src, PNGDEC *d)
{
    unsigned char b[8 + 8 + 13];

    if (src_read(src, b, sizeof(b)) != sizeof(b) || memcmp(b, png_signature, 8) ||
        be32(b + 8) != 13 || memcmp(b + 12, "IHDR", 4))
    {
        return PICERR_FORMAT;
    }
    d->w = (int)be32(b + 16);
    d->h = (int)be32(b + 20);
    d->depth = b[24];
    d->ctype = b[25];
    d->interlace = b[28];
    if (be32(b + 16) == 0 || be32(b + 20) == 0 || be32(b + 16) > 0x7FFFFFFF ||
        be32(b + 20) > 0x7FFFFFFF || b[26] != 0 || b[27] != 0 || b[28] > 1)
    {
        return PICERR_FORMAT;
    }
    switch (d->ctype)
    {
    case 0:
        d->channels = 1;
        if (d->depth != 1 && d->depth != 2 && d->depth != 4 && d->depth != 8 && d->depth != 16)
            return PICERR_FORMAT;
        break;
    case 3:
        d->channels = 1;
        if (d->depth != 1 && d->depth != 2 && d->depth != 4 && d->depth != 8)
            return PICERR_FORMAT;
        break;
    case 2:
    case 4:
    case 6:
        d->channels = d->ctype == 2 ? 3 : d->ctype == 4 ? 2 : 4;
        if (d->depth != 8 && d->depth != 16)
            return PICERR_FORMAT;
        break;
    default:
        return PICERR_FORMAT;
    }
    d->bpp = (d->channels * d->depth + 7) / 8;
    return src_skip(src, 4) ? PICERR_FORMAT : 0;      /* the CRC */
}

static unsigned
png_sample(const unsigned char *p, int i, int depth)
{
    switch (depth)
    {
    case 8:
        return p[i];
    case 16:
        return ((unsigned)p[i * 2] << 8) | p[i * 2 + 1];
    default:
    {
        int bit = i * depth;
        return (p[bit >> 3] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1);
    }
    }
}

static unsigned char
png_scale(unsigned v, int depth)
{
    switch (depth)
    {
    case 1: return (unsigned char)(v * 255);
    case 2: return (unsigned char)(v * 85);
    case 4: return (unsigned char)(v * 17);
    case 16: return (unsigned char)(v >> 8);
    default: return (unsigned char)v;
    }
}

static void
png_convert(PNGDEC *d, const unsigned char *p, int n, unsigned char *o)
{
    int i, depth = d->depth;

    for (i = 0; i < n; i++, o += 4)
    {
        unsigned v, r, g, b;
        switch (d->ctype)
        {
        case 0:
            v = png_sample(p, i, depth);
            o[0] = o[1] = o[2] = png_scale(v, depth);
            o[3] = (d->trns && v == d->trnsv[0]) ? 0 : 255;
            break;
        case 2:
            r = png_sample(p, i * 3, depth);
            g = png_sample(p, i * 3 + 1, depth);
            b = png_sample(p, i * 3 + 2, depth);
            o[0] = png_scale(r, depth);
            o[1] = png_scale(g, depth);
            o[2] = png_scale(b, depth);
            o[3] = (d->trns && r == d->trnsv[0] && g == d->trnsv[1] && b == d->trnsv[2]) ? 0 : 255;
            break;
        case 3:
            v = png_sample(p, i, depth);
            if ((int)v < d->npal)
            {
                memcpy(o, d->pal + v * 4, 4);
            }
            else
            {
                o[0] = o[1] = o[2] = 0;
                o[3] = 255;
            }
            break;
        case 4:
            o[0] = o[1] = o[2] = png_scale(png_sample(p, i * 2, depth), depth);
            o[3] = png_scale(png_sample(p, i * 2 + 1, depth), depth);
            break;
        default:
            o[0] = png_scale(png_sample(p, i * 4, depth), depth);
            o[1] = png_scale(png_sample(p, i * 4 + 1, depth), depth);
            o[2] = png_scale(png_sample(p, i * 4 + 2, depth), depth);
            o[3] = png_scale(png_sample(p, i * 4 + 3, depth), depth);
            break;
        }
    }
}

static int
paeth(int a, int b, int c)
{
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc)
        return a;
    return pb <= pc ? b : c;
}

static int
png_unfilter(unsigned char *row, const unsigned char *prev, size_t n, int bpp, int filter)
{
    size_t i;

    switch (filter)
    {
    case 0:
        break;
    case 1:
        for (i = bpp; i < n; i++)
            row[i] = (unsigned char)(row[i] + row[i - bpp]);
        break;
    case 2:
        for (i = 0; i < n; i++)
            row[i] = (unsigned char)(row[i] + prev[i]);
        break;
    case 3:
        for (i = 0; i < n; i++)
            row[i] = (unsigned char)(row[i] + (((i >= (size_t)bpp ? row[i - bpp] : 0) + prev[i]) >> 1));
        break;
    case 4:
        for (i = 0; i < n; i++)
        {
            int a = i >= (size_t)bpp ? row[i - bpp] : 0;
            int c = i >= (size_t)bpp ? prev[i - bpp] : 0;
            row[i] = (unsigned char)(row[i] + paeth(a, prev[i], c));
        }
        break;
    default:
        return PICERR_FORMAT;
    }
    return 0;
}

/* The next pass with pixels; done after the last one */
static void
png_next_pass(PNGDEC *d)
{
    for (;;)
    {
        if (!d->interlace)
        {
            if (d->pass > 0)
            {
                d->done = 1;
                return;
            }
            d->passw = d->w;
            d->passh = d->h;
        }
        else
        {
            if (d->pass >= 7)
            {
                d->done = 1;
                return;
            }
            d->passw = d->w > adam7_x0[d->pass] ?
                       (d->w - adam7_x0[d->pass] + adam7_dx[d->pass] - 1) / adam7_dx[d->pass] : 0;
            d->passh = d->h > adam7_y0[d->pass] ?
                       (d->h - adam7_y0[d->pass] + adam7_dy[d->pass] - 1) / adam7_dy[d->pass] : 0;
        }
        d->pass++;
        if (d->passw && d->passh)
            break;
    }
    d->rowbytes = ((size_t)d->passw * d->channels * d->depth + 7) / 8;
    d->passrow = 0;
    d->pos = 0;
    memset(d->prev, 0, d->rowbytes + 1);
}

static int
png_row(PNGDEC *d)
{
    unsigned char *t;
    int result = png_unfilter(d->cur + 1, d->prev + 1, d->rowbytes, d->bpp, d->cur[0]);

    if (result)
        return result;
    png_convert(d, d->cur + 1, d->passw, d->rgba);
    if (!d->interlace)
    {
        scaler_row(d->sc, d->rgba);
    }
    else
    {
        int p = d->pass - 1, i;
        unsigned char *o = d->full + ((size_t)(adam7_y0[p] + d->passrow * adam7_dy[p]) * d->w +
                                      adam7_x0[p]) * 4;
        for (i = 0; i < d->passw; i++, o += adam7_dx[p] * 4)
            memcpy(o, d->rgba + i * 4, 4);
    }
    t = d->cur;
    d->cur = d->prev;
    d->prev = t;
    d->pos = 0;
    if (++d->passrow == d->passh)
        png_next_pass(d);
    return 0;
}

static int
png_feed(PNGDEC *d, const unsigned char *data, size_t n)
{
    while (n && !d->done)
    {
        size_t want = d->rowbytes + 1 - d->pos, k = n < want ? n : want;
        memcpy(d->cur + d->pos, data, k);
        d->pos += k;
        data += k;
        n -= k;
        if (d->pos == d->rowbytes + 1)
        {
            int result = png_row(d);
            if (result)
                return result;
        }
    }
    return 0;
}

static int
png_idat(PICSRC *src, PNGDEC *d, unsigned long len)
{
    unsigned char in[IO_CHUNK], out[IO_CHUNK];

    while (len)
    {
        size_t k = len < sizeof(in) ? len : sizeof(in);
        if (src_read(src, in, k) != k)
            return PICERR_FORMAT;
        len -= (unsigned long)k;
        if (d->zend || d->done)
            continue;
        d->z.next_in = in;
        d->z.avail_in = (uInt)k;
        while (d->z.avail_in && !d->zend)
        {
            int ret, result;
            d->z.next_out = out;
            d->z.avail_out = sizeof(out);
            ret = inflate(&d->z, Z_NO_FLUSH);
            if (ret == Z_STREAM_END)
                d->zend = 1;
            else if (ret != Z_OK && ret != Z_BUF_ERROR)
                return ret == Z_MEM_ERROR ? PICERR_MEMORY : PICERR_FORMAT;
            result = png_feed(d, out, sizeof(out) - d->z.avail_out);
            if (result)
                return result;
            if (ret == Z_BUF_ERROR)
                break;
        }
        /* what inflate still holds */
        while (!d->zend && !d->done)
        {
            int ret, result;
            d->z.next_out = out;
            d->z.avail_out = sizeof(out);
            ret = inflate(&d->z, Z_NO_FLUSH);
            if (ret == Z_STREAM_END)
                d->zend = 1;
            else if (ret != Z_OK && ret != Z_BUF_ERROR)
                return PICERR_FORMAT;
            result = png_feed(d, out, sizeof(out) - d->z.avail_out);
            if (result)
                return result;
            if (d->z.avail_out != 0)
                break;
        }
    }
    return src_skip(src, 4) ? PICERR_FORMAT : 0;
}

static int
png_decode(PICSRC *src, PICOUT *out)
{
    PNGDEC d;
    unsigned char b[8];
    int result, started = 0, i;

    memset(&d, 0, sizeof(d));
    result = png_header(src, &d);
    if (result)
        return result;
    if (d.w > MAX_SIDE || d.h > MAX_SIDE)
        return PICERR_TOOLARGE;
    if (d.interlace && (size_t)d.w * d.h > MAX_INTERLACED)
        return PICERR_TOOLARGE;

    for (;;)
    {
        unsigned long len;
        if (src_read(src, b, 8) != 8)
        {
            result = PICERR_FORMAT;
            break;
        }
        len = be32(b);
        if (len > 0x7FFFFFFF)
        {
            result = PICERR_FORMAT;
            break;
        }
        if (!memcmp(b + 4, "PLTE", 4) && !started)
        {
            unsigned char pal[768];
            if (len % 3 || len > 768 || src_read(src, pal, len) != len || src_skip(src, 4))
            {
                result = PICERR_FORMAT;
                break;
            }
            d.npal = (int)(len / 3);
            for (i = 0; i < d.npal; i++)
            {
                d.pal[i * 4] = pal[i * 3];
                d.pal[i * 4 + 1] = pal[i * 3 + 1];
                d.pal[i * 4 + 2] = pal[i * 3 + 2];
                d.pal[i * 4 + 3] = 255;
            }
        }
        else if (!memcmp(b + 4, "tRNS", 4) && !started)
        {
            unsigned char t[256];
            if (len > 256 || src_read(src, t, len) != len || src_skip(src, 4))
            {
                result = PICERR_FORMAT;
                break;
            }
            if (d.ctype == 3)
            {
                for (i = 0; i < (int)len; i++)
                    d.pal[i * 4 + 3] = t[i];
            }
            else if (d.ctype == 0 && len >= 2)
            {
                d.trns = 1;
                d.trnsv[0] = ((unsigned)t[0] << 8) | t[1];
            }
            else if (d.ctype == 2 && len >= 6)
            {
                d.trns = 1;
                for (i = 0; i < 3; i++)
                    d.trnsv[i] = ((unsigned)t[i * 2] << 8) | t[i * 2 + 1];
            }
        }
        else if (!memcmp(b + 4, "IDAT", 4))
        {
            if (!started)
            {
                size_t full = (((size_t)d.w * d.channels * d.depth + 7) / 8) + 1;
                if (d.ctype == 3 && !d.npal)
                {
                    result = PICERR_FORMAT;
                    break;
                }
                started = 1;
                result = scaler_new(out, d.w, d.h, &d.sc);
                if (result)
                    break;
                d.cur = malloc(full);
                d.prev = malloc(full);
                d.rgba = malloc((size_t)d.w * 4);
                if (d.interlace)
                    d.full = calloc((size_t)d.w * d.h, 4);
                if (!d.cur || !d.prev || !d.rgba || (d.interlace && !d.full) ||
                    inflateInit(&d.z) != Z_OK)
                {
                    result = PICERR_MEMORY;
                    break;
                }
                d.zinit = 1;
                png_next_pass(&d);
            }
            result = png_idat(src, &d, len);
            if (result)
                break;
        }
        else if (!memcmp(b + 4, "IEND", 4))
        {
            result = d.done ? 0 : PICERR_FORMAT;
            break;
        }
        else if (src_skip(src, len + 4))
        {
            result = PICERR_FORMAT;
            break;
        }
        if (d.done)
        {
            result = 0;
            break;
        }
    }

    if (!result && d.interlace)
    {
        int y;
        for (y = 0; y < d.h; y++)
            scaler_row(d.sc, d.full + (size_t)y * d.w * 4);
    }
    if (!result && (!d.sc || !scaler_done(d.sc)))
        result = PICERR_FORMAT;
    if (d.zinit)
        inflateEnd(&d.z);
    free(d.cur);
    free(d.prev);
    free(d.rgba);
    free(d.full);
    scaler_free(d.sc);
    return result;
}

/* BMP ------------------------------------------------------------------- */

typedef struct BMPDEC
{
    int w, h, topdown, bpp, compression;
    unsigned long offset;
    unsigned long masks[4];     /* red, green, blue, alpha */
    unsigned char pal[256 * 4];
    int npal;
} BMPDEC;

static int
bmp_header(PICSRC *src, BMPDEC *d)
{
    unsigned char b[14 + 124];
    unsigned long hsize;
    size_t got;
    long h;

    memset(d, 0, sizeof(*d));
    got = src_read(src, b, 18);
    if (got != 18 || b[0] != 'B' || b[1] != 'M')
        return PICERR_FORMAT;
    d->offset = le32(b + 10);
    hsize = le32(b + 14);
    if (hsize < 12 || hsize > 4096)
        return PICERR_FORMAT;
    got = hsize > 124 ? 124 : hsize;
    if (src_read(src, b + 18, got - 4) != got - 4)
        return PICERR_FORMAT;
    if (hsize == 12)
    {
        d->w = (int)le16(b + 18);
        h = (long)le16(b + 20);
        d->bpp = (int)le16(b + 24);
        d->compression = 0;
    }
    else
    {
        if (hsize < 40)
            return PICERR_FORMAT;
        d->w = (int)(long)le32(b + 18);
        h = (long)le32(b + 22);
        if (le32(b + 22) & 0x80000000ul)
            h = -(long)(0xFFFFFFFFul - le32(b + 22) + 1);
        d->bpp = (int)le16(b + 28);
        d->compression = (int)le32(b + 30);
        if (hsize >= 52)
        {
            d->masks[0] = le32(b + 54);
            d->masks[1] = le32(b + 58);
            d->masks[2] = le32(b + 62);
        }
        if (hsize >= 56)
            d->masks[3] = le32(b + 66);
    }
    d->topdown = h < 0;
    d->h = (int)(h < 0 ? -h : h);
    if (le32(b + 18) & 0x80000000ul || d->w <= 0 || d->h <= 0)
        return PICERR_FORMAT;
    if (hsize > 124 && src_skip(src, hsize - 124))
        return PICERR_FORMAT;

    if (d->compression == 1 || d->compression == 2 || d->compression == 4 || d->compression == 5)
        return PICERR_UNSUPPORTED;      /* RLE, or a JPEG or PNG inside */
    if (d->compression != 0 && d->compression != 3 && d->compression != 6)
        return PICERR_FORMAT;
    if ((d->compression == 3 || d->compression == 6) && hsize == 40)
    {
        unsigned char m[16];
        int n = d->compression == 6 ? 16 : 12, i;
        if (src_read(src, m, n) != (size_t)n)
            return PICERR_FORMAT;
        for (i = 0; i < n / 4; i++)
            d->masks[i] = le32(m + i * 4);
    }
    switch (d->bpp)
    {
    case 1:
    case 4:
    case 8:
    {
        unsigned long used = hsize >= 40 ? le32(b + 46) : 0;
        int entry = hsize == 12 ? 3 : 4, i;
        unsigned char p[256 * 4];
        d->npal = (used && used <= (1ul << d->bpp)) ? (int)used : 1 << d->bpp;
        got = (size_t)d->npal * entry;
        if (src_read(src, p, got) != got)
            return PICERR_FORMAT;
        for (i = 0; i < d->npal; i++)
        {
            d->pal[i * 4] = p[i * entry + 2];
            d->pal[i * 4 + 1] = p[i * entry + 1];
            d->pal[i * 4 + 2] = p[i * entry];
            d->pal[i * 4 + 3] = 255;
        }
        break;
    }
    case 16:
        if (d->compression == 0)
        {
            d->masks[0] = 0x7C00;
            d->masks[1] = 0x03E0;
            d->masks[2] = 0x001F;
            d->masks[3] = 0;
        }
        break;
    case 24:
        break;
    case 32:
        if (d->compression == 0)
        {
            d->masks[0] = 0x00FF0000;
            d->masks[1] = 0x0000FF00;
            d->masks[2] = 0x000000FF;
            d->masks[3] = 0;
        }
        break;
    default:
        return PICERR_FORMAT;
    }
    if ((d->bpp == 16 || d->bpp == 32) && (!d->masks[0] || !d->masks[1] || !d->masks[2]))
        return PICERR_FORMAT;
    return 0;
}

static unsigned char
bmp_field(unsigned long v, unsigned long mask)
{
    int shift = 0, bits = 0;
    if (!mask)
        return 255;
    while (!(mask & 1))
    {
        mask >>= 1;
        shift++;
    }
    while (mask & 1)
    {
        mask >>= 1;
        bits++;
    }
    v >>= shift;
    if (bits >= 8)
        return (unsigned char)((bits < 32 ? v & ((1ul << bits) - 1) : v) >> (bits - 8));
    v &= (1ul << bits) - 1;
    return (unsigned char)((v * 255) / ((1ul << bits) - 1));
}

static int
bmp_decode(PICSRC *src, PICOUT *out)
{
    BMPDEC d;
    SCALER *sc = NULL;
    unsigned char *row = NULL, *rgba = NULL;
    unsigned long stride;
    int result, y, x;

    result = bmp_header(src, &d);
    if (result)
        return result;
    if (d.w > MAX_SIDE || d.h > MAX_SIDE)
        return PICERR_TOOLARGE;
    stride = (((unsigned long)d.w * d.bpp + 31) / 32) * 4;
    result = scaler_new(out, d.w, d.h, &sc);
    if (result)
        return result;
    row = malloc(stride);
    rgba = malloc((size_t)d.w * 4);
    if (!row || !rgba)
    {
        result = PICERR_MEMORY;
        goto done;
    }
    for (y = 0; y < d.h; y++)
    {
        unsigned long line = d.topdown ? (unsigned long)y : (unsigned long)(d.h - 1 - y);
        unsigned char *o = rgba;
        if (src_seek(src, d.offset + line * stride) || src_read(src, row, stride) != stride)
        {
            result = PICERR_FORMAT;
            goto done;
        }
        for (x = 0; x < d.w; x++, o += 4)
        {
            unsigned long v;
            switch (d.bpp)
            {
            case 1:
            case 4:
            case 8:
            {
                int bit = x * d.bpp, i = (row[bit >> 3] >> (8 - d.bpp - (bit & 7))) &
                                         ((1 << d.bpp) - 1);
                if (i < d.npal)
                {
                    memcpy(o, d.pal + i * 4, 4);
                }
                else
                {
                    o[0] = o[1] = o[2] = 0;
                    o[3] = 255;
                }
                break;
            }
            case 24:
                o[0] = row[x * 3 + 2];
                o[1] = row[x * 3 + 1];
                o[2] = row[x * 3];
                o[3] = 255;
                break;
            default:
                v = d.bpp == 16 ? le16(row + x * 2) : le32(row + x * 4);
                o[0] = bmp_field(v, d.masks[0]);
                o[1] = bmp_field(v, d.masks[1]);
                o[2] = bmp_field(v, d.masks[2]);
                o[3] = bmp_field(v, d.masks[3]);
                break;
            }
        }
        scaler_row(sc, rgba);
    }
    result = 0;
done:
    free(row);
    free(rgba);
    scaler_free(sc);
    return result;
}

/* JPEG ------------------------------------------------------------------ */

typedef struct JERR
{
    struct jpeg_error_mgr pub;
    jmp_buf jump;
} JERR;

typedef struct JSRC
{
    struct jpeg_source_mgr pub;
    PICSRC *src;
    JOCTET buf[IO_CHUNK];
} JSRC;

static void
jpeg_fail(j_common_ptr ci)
{
    longjmp(((JERR *)ci->err)->jump, 1);
}

static void
jpeg_quiet(j_common_ptr ci, int level)
{
    (void)ci;
    (void)level;
}

static void
jsrc_init(j_decompress_ptr ci)
{
    (void)ci;
}

static boolean
jsrc_fill(j_decompress_ptr ci)
{
    JSRC *s = (JSRC *)ci->src;
    size_t n = src_read(s->src, s->buf, sizeof(s->buf));
    if (!n)
    {
        /* a damaged file ends as a JPEG does */
        s->buf[0] = 0xFF;
        s->buf[1] = JPEG_EOI;
        n = 2;
    }
    s->pub.next_input_byte = s->buf;
    s->pub.bytes_in_buffer = n;
    return TRUE;
}

static void
jsrc_skip(j_decompress_ptr ci, long n)
{
    JSRC *s = (JSRC *)ci->src;
    if (n <= 0)
        return;
    while ((size_t)n > s->pub.bytes_in_buffer)
    {
        n -= (long)s->pub.bytes_in_buffer;
        jsrc_fill(ci);
    }
    s->pub.next_input_byte += n;
    s->pub.bytes_in_buffer -= n;
}

static void
jsrc_term(j_decompress_ptr ci)
{
    (void)ci;
}

/* The JPEG's size (out NULL), or the picture scaled */
static int
jpeg_run(PICSRC *src, PICOUT *out, int *width, int *height)
{
    struct jpeg_decompress_struct ci;
    JERR err;
    JSRC js;
    SCALER *volatile sc = NULL;
    unsigned char *volatile line = NULL;
    unsigned char *volatile rgba = NULL;
    volatile int created = 0, result = PICERR_FORMAT;

    memset(&ci, 0, sizeof(ci));
    ci.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = jpeg_fail;
    err.pub.emit_message = jpeg_quiet;
    if (setjmp(err.jump))
    {
        if (created)
            jpeg_destroy_decompress(&ci);
        free(line);
        free(rgba);
        scaler_free(sc);
        return result;
    }
    jpeg_create_decompress(&ci);
    created = 1;
    memset(&js.pub, 0, sizeof(js.pub));
    js.src = src;
    js.pub.init_source = jsrc_init;
    js.pub.fill_input_buffer = jsrc_fill;
    js.pub.skip_input_data = jsrc_skip;
    js.pub.resync_to_restart = jpeg_resync_to_restart;
    js.pub.term_source = jsrc_term;
    ci.src = &js.pub;
    jpeg_read_header(&ci, TRUE);
    if (width)
        *width = (int)ci.image_width;
    if (height)
        *height = (int)ci.image_height;

    if (out)
    {
        unsigned denom = 8;
        SCALER *s;
        int r;

        if (ci.image_width > MAX_SIDE * 4 || ci.image_height > MAX_SIDE * 4)
        {
            result = PICERR_TOOLARGE;
            longjmp(err.jump, 1);
        }
        /* the smallest the DCT gives that is not smaller than wanted */
        while (denom > 1 && ((ci.image_width + denom - 1) / denom < (unsigned)out->width ||
                             (ci.image_height + denom - 1) / denom < (unsigned)out->height))
        {
            denom /= 2;
        }
        ci.scale_num = 1;
        ci.scale_denom = denom;
        if (ci.jpeg_color_space == JCS_CMYK || ci.jpeg_color_space == JCS_YCCK)
            ci.out_color_space = JCS_CMYK;
        else if (ci.jpeg_color_space == JCS_GRAYSCALE)
            ci.out_color_space = JCS_GRAYSCALE;
        else
            ci.out_color_space = JCS_RGB;
        jpeg_start_decompress(&ci);
        if (ci.output_width > MAX_SIDE || ci.output_height > MAX_SIDE)
        {
            result = PICERR_TOOLARGE;
            longjmp(err.jump, 1);
        }
        r = scaler_new(out, (int)ci.output_width, (int)ci.output_height, &s);
        if (r)
        {
            result = r;
            longjmp(err.jump, 1);
        }
        sc = s;
        line = malloc((size_t)ci.output_width * ci.output_components);
        rgba = malloc((size_t)ci.output_width * 4);
        if (!line || !rgba)
        {
            result = PICERR_MEMORY;
            longjmp(err.jump, 1);
        }
        while (ci.output_scanline < ci.output_height)
        {
            JSAMPROW rows[1];
            unsigned char *p = line, *o = rgba;
            unsigned x;
            rows[0] = line;
            if (jpeg_read_scanlines(&ci, rows, 1) != 1)
                longjmp(err.jump, 1);
            for (x = 0; x < ci.output_width; x++, o += 4)
            {
                switch (ci.output_components)
                {
                case 1:
                    o[0] = o[1] = o[2] = *p++;
                    break;
                case 3:
                    o[0] = p[0];
                    o[1] = p[1];
                    o[2] = p[2];
                    p += 3;
                    break;
                default:
                {
                    /* Adobe's CMYK is stored inverted */
                    unsigned c = p[0], m = p[1], y = p[2], k = p[3];
                    if (!ci.saw_Adobe_marker)
                    {
                        c = 255 - c;
                        m = 255 - m;
                        y = 255 - y;
                        k = 255 - k;
                    }
                    o[0] = (unsigned char)((c * k + 127) / 255);
                    o[1] = (unsigned char)((m * k + 127) / 255);
                    o[2] = (unsigned char)((y * k + 127) / 255);
                    p += ci.output_components;
                    break;
                }
                }
                o[3] = 255;
            }
            scaler_row(sc, rgba);
        }
        jpeg_finish_decompress(&ci);
    }
    jpeg_destroy_decompress(&ci);
    free(line);
    free(rgba);
    scaler_free(sc);
    return 0;
}

/* Reading --------------------------------------------------------------- */

static int
pic_kind(PICSRC *src)
{
    unsigned char b[8];
    size_t got = src_read(src, b, sizeof(b));

    if (src_seek(src, 0))
        return PIC_NONE;
    if (got == 8 && !memcmp(b, png_signature, 8))
        return PIC_PNG;
    if (got >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF)
        return PIC_JPEG;
    if (got >= 2 && b[0] == 'B' && b[1] == 'M')
        return PIC_BMP;
    return PIC_NONE;
}

int
pic_probe(PICSRC *src, int *type, int *width, int *height)
{
    int result;

    *type = pic_kind(src);
    switch (*type)
    {
    case PIC_PNG:
    {
        PNGDEC d;
        memset(&d, 0, sizeof(d));
        result = png_header(src, &d);
        *width = d.w;
        *height = d.h;
        break;
    }
    case PIC_BMP:
    {
        BMPDEC d;
        result = bmp_header(src, &d);
        *width = d.w;
        *height = d.h;
        break;
    }
    case PIC_JPEG:
        result = jpeg_run(src, NULL, width, height);
        break;
    default:
        return PICERR_FORMAT;
    }
    if (src_seek(src, 0) && !result)
        result = PICERR_FORMAT;
    if (!result && (*width <= 0 || *height <= 0))
        result = PICERR_FORMAT;
    return result;
}

int
pic_decode(PICSRC *src, PICOUT *out)
{
    if (out->width <= 0 || out->height <= 0 || out->width > MAX_SIDE || out->height > MAX_SIDE)
        return PICERR_FORMAT;
    switch (pic_kind(src))
    {
    case PIC_PNG:
        return png_decode(src, out);
    case PIC_JPEG:
        return jpeg_run(src, out, NULL, NULL);
    case PIC_BMP:
        return bmp_decode(src, out);
    default:
        return PICERR_FORMAT;
    }
}

void
pic_fit(int width, int height, int boxw, int boxh, int grow, int *w, int *h)
{
    if (width <= 0 || height <= 0 || boxw <= 0 || boxh <= 0)
    {
        *w = *h = 0;
        return;
    }
    if (!grow && width <= boxw && height <= boxh)
    {
        *w = width;
        *h = height;
        return;
    }
    if ((unsigned long long)width * boxh > (unsigned long long)height * boxw)
    {
        *w = boxw;
        *h = (int)(((unsigned long long)height * boxw + width / 2) / width);
    }
    else
    {
        *h = boxh;
        *w = (int)(((unsigned long long)width * boxh + height / 2) / height);
    }
    if (*w < 1)
        *w = 1;
    if (*h < 1)
        *h = 1;
}

/* Writing PNG ----------------------------------------------------------- */

typedef struct OBUF
{
    unsigned char *data;
    size_t len, cap;
    int err;
} OBUF;

static int
ob_reserve(OBUF *b, size_t more)
{
    if (b->err)
        return -1;
    if (b->len + more > b->cap)
    {
        size_t cap = b->cap ? b->cap : 65536;
        unsigned char *p;
        while (cap < b->len + more)
            cap *= 2;
        p = realloc(b->data, cap);
        if (!p)
        {
            b->err = 1;
            return -1;
        }
        b->data = p;
        b->cap = cap;
    }
    return 0;
}

static void
ob_put(OBUF *b, const void *data, size_t n)
{
    if (ob_reserve(b, n))
        return;
    memcpy(b->data + b->len, data, n);
    b->len += n;
}

static void
ob_be32(OBUF *b, unsigned long v)
{
    unsigned char p[4];
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
    ob_put(b, p, 4);
}

/* A chunk's CRC, over its type and data that end the buffer */
static void
ob_crc(OBUF *b, size_t start)
{
    if (!b->err)
        ob_be32(b, crc32(0, b->data + start, (uInt)(b->len - start)));
}

int
pic_encode_png(const unsigned char *rgba, int width, int height, int alpha,
               unsigned char **png, size_t *length)
{
    OBUF b;
    z_stream z;
    int channels = alpha ? 4 : 3, y, f, result = 0;
    size_t rowbytes = (size_t)width * channels, i, start;
    unsigned char *raw[2], *cand[5], ihdr[13];

    *png = NULL;
    *length = 0;
    memset(&b, 0, sizeof(b));
    memset(&z, 0, sizeof(z));
    raw[0] = calloc(rowbytes, 1);
    raw[1] = calloc(rowbytes, 1);
    for (f = 0; f < 5; f++)
        cand[f] = malloc(rowbytes + 1);
    if (!raw[0] || !raw[1] || !cand[0] || !cand[1] || !cand[2] || !cand[3] || !cand[4] ||
        deflateInit(&z, 6) != Z_OK)
    {
        result = PICERR_MEMORY;
        goto done;
    }

    ob_put(&b, png_signature, 8);
    ob_be32(&b, 13);
    start = b.len;
    ob_put(&b, "IHDR", 4);
    ihdr[0] = (unsigned char)(width >> 24);
    ihdr[1] = (unsigned char)(width >> 16);
    ihdr[2] = (unsigned char)(width >> 8);
    ihdr[3] = (unsigned char)width;
    ihdr[4] = (unsigned char)(height >> 24);
    ihdr[5] = (unsigned char)(height >> 16);
    ihdr[6] = (unsigned char)(height >> 8);
    ihdr[7] = (unsigned char)height;
    ihdr[8] = 8;
    ihdr[9] = alpha ? 6 : 2;
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    ob_put(&b, ihdr, 13);
    ob_crc(&b, start);

    ob_be32(&b, 0);         /* the length of IDAT, set at the end */
    start = b.len;
    ob_put(&b, "IDAT", 4);

    for (y = 0; y < height && !b.err; y++)
    {
        unsigned char *cur = raw[y & 1], *prev = raw[(y & 1) ^ 1];
        const unsigned char *p = rgba + (size_t)y * width * 4;
        unsigned long best = 0xFFFFFFFFul;
        int bestf = 0, x;

        for (x = 0; x < width; x++, p += 4)
            memcpy(cur + (size_t)x * channels, p, channels);

        /* the filter whose bytes are the smallest, as signed values */
        for (f = 0; f < 5; f++)
        {
            unsigned char *o = cand[f];
            unsigned long sum = 0;
            o[0] = (unsigned char)f;
            for (i = 0; i < rowbytes; i++)
            {
                int a = i >= (size_t)channels ? cur[i - channels] : 0;
                int c = i >= (size_t)channels ? prev[i - channels] : 0;
                int pr = y ? prev[i] : 0;
                unsigned char v;
                if (!y)
                    c = 0;
                switch (f)
                {
                case 0: v = cur[i]; break;
                case 1: v = (unsigned char)(cur[i] - a); break;
                case 2: v = (unsigned char)(cur[i] - pr); break;
                case 3: v = (unsigned char)(cur[i] - ((a + pr) >> 1)); break;
                default: v = (unsigned char)(cur[i] - paeth(a, pr, c)); break;
                }
                o[i + 1] = v;
                sum += v < 128 ? v : 256 - v;
            }
            if (sum < best)
            {
                best = sum;
                bestf = f;
            }
        }

        z.next_in = cand[bestf];
        z.avail_in = (uInt)(rowbytes + 1);
        while (z.avail_in && !b.err)
        {
            if (ob_reserve(&b, 65536))
                break;
            z.next_out = b.data + b.len;
            z.avail_out = (uInt)(b.cap - b.len);
            if (deflate(&z, Z_NO_FLUSH) == Z_STREAM_ERROR)
                b.err = 1;
            b.len = b.cap - z.avail_out;
        }
    }
    for (;;)
    {
        int ret;
        if (b.err || ob_reserve(&b, 65536))
            break;
        z.next_out = b.data + b.len;
        z.avail_out = (uInt)(b.cap - b.len);
        ret = deflate(&z, Z_FINISH);
        b.len = b.cap - z.avail_out;
        if (ret == Z_STREAM_END)
            break;
        if (ret != Z_OK && ret != Z_BUF_ERROR)
        {
            b.err = 1;
            break;
        }
    }
    if (!b.err)
    {
        unsigned long n = (unsigned long)(b.len - start - 4);
        b.data[start - 4] = (unsigned char)(n >> 24);
        b.data[start - 3] = (unsigned char)(n >> 16);
        b.data[start - 2] = (unsigned char)(n >> 8);
        b.data[start - 1] = (unsigned char)n;
        ob_crc(&b, start);
        ob_be32(&b, 0);
        start = b.len;
        ob_put(&b, "IEND", 4);
        ob_crc(&b, start);
    }
    if (b.err)
    {
        result = PICERR_MEMORY;
        free(b.data);
    }
    else
    {
        *png = b.data;
        *length = b.len;
    }
done:
    deflateEnd(&z);
    free(raw[0]);
    free(raw[1]);
    for (f = 0; f < 5; f++)
        free(cand[f]);
    return result;
}
