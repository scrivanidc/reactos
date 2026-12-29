/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: tests of picture.c and doc.c on the build host
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * With Z the zlib of the tree (sdk/lib/3rdparty/zlib), ZI its headers
 * (sdk/include/reactos/libs/zlib) and the host's libjpeg:
 *
 *   python3 mkpics.py pics
 *   cc -O2 -Wall -I.. -I$ZI -I$Z/contrib/minizip -o pictest pictest.c \
 *      ../picture.c ../doc.c $Z/adler32.c $Z/crc32.c $Z/deflate.c \
 *      $Z/inflate.c $Z/inffast.c $Z/inftrees.c $Z/trees.c $Z/zutil.c \
 *      $Z/contrib/minizip/ioapi.c $Z/contrib/minizip/zip.c \
 *      $Z/contrib/minizip/unzip.c -ljpeg
 *   ./pictest pics out.slides
 *
 * It decodes every picture of mkpics.py and compares its pixels, scales,
 * writes PNG and reads it back, decodes JPEGs the host's libjpeg writes,
 * then writes a presentation with pictures, reads it back and saves it
 * again, also after a slide is deleted (its picture kept for an undo).
 */

#include <stdlib.h>
#include <string.h>
#include "slides.h"
#include <jpeglib.h>

static int failures, checks;

#define CHECK(c, ...) \
    do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
         printf(__VA_ARGS__); printf("\n"); } } while (0)

static unsigned char *
slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    unsigned char *p;
    long n;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = malloc(n + 1);
    if (fread(p, 1, n, f) != (size_t)n)
        n = 0;
    fclose(f);
    *len = (size_t)n;
    return p;
}

static void
wpath(wchar_t *w, const char *dir, const char *name)
{
    char buf[512];
    size_t i;
    snprintf(buf, sizeof(buf), "%s/%s", dir, name);
    for (i = 0; buf[i]; i++)
        w[i] = (wchar_t)buf[i];
    w[i] = 0;
}

static void
test_list(const char *dir)
{
    char path[512], name[128], expect[32];
    int w, h, n = 0;
    FILE *lst;

    snprintf(path, sizeof(path), "%s/list.txt", dir);
    lst = fopen(path, "r");
    if (!lst)
    {
        printf("no %s\n", path);
        exit(1);
    }
    while (fscanf(lst, "%127s %d %d %31s", name, &w, &h, expect) == 4)
    {
        size_t len, elen;
        unsigned char *data, *want, *bits;
        PICSRC src;
        PICOUT out;
        int type, pw, ph, r;
        char base[128], *dot;

        n++;
        snprintf(path, sizeof(path), "%s/%s", dir, name);
        data = slurp(path, &len);
        CHECK(data != NULL, "%s missing", name);
        if (!data)
            continue;
        picsrc_memory(&src, data, len);
        r = pic_probe(&src, &type, &pw, &ph);
        if (!strcmp(expect, "unsupported"))
        {
            memset(&out, 0, sizeof(out));
            out.width = w;
            out.height = h;
            out.format = PICOUT_RGBA;
            out.stride = w * 4;
            out.bits = malloc(w * h * 4);
            CHECK(r == PICERR_UNSUPPORTED || pic_decode(&src, &out) == PICERR_UNSUPPORTED,
                  "%s: not refused as unsupported (%d)", name, r);
            free(out.bits);
            free(data);
            continue;
        }
        CHECK(r == 0 && pw == w && ph == h, "%s: probe %d %dx%d", name, r, pw, ph);
        strcpy(base, name);
        dot = strrchr(base, '.');
        *dot = 0;
        snprintf(path, sizeof(path), "%s/%s.rgba", dir, base);
        want = slurp(path, &elen);
        CHECK(want && elen == (size_t)w * h * 4, "%s: expected pixels", name);
        bits = malloc(w * h * 4);
        memset(&out, 0, sizeof(out));
        out.width = w;
        out.height = h;
        out.format = PICOUT_RGBA;
        out.stride = w * 4;
        out.bits = bits;
        r = pic_decode(&src, &out);
        CHECK(r == 0, "%s: decode %d", name, r);
        if (!r && want)
        {
            int i, bad = -1;
            for (i = 0; i < w * h * 4; i++)
            {
                /* a fully transparent pixel has no color */
                if (bits[i] != want[i] && !(want[(i / 4) * 4 + 3] == 0 && bits[(i / 4) * 4 + 3] == 0))
                {
                    bad = i;
                    break;
                }
            }
            CHECK(bad < 0, "%s: pixel %d,%d byte %d is %d, not %d", name, (bad / 4) % w,
                  (bad / 4) / w, bad % 4, bad >= 0 ? bits[bad] : 0, bad >= 0 ? want[bad] : 0);
        }
        /* from a FILE too, in BGR on a background */
        if (!r && want)
        {
            FILE *f;
            unsigned char *bgr = malloc(w * h * 3);
            int i, bad = -1;
            snprintf(path, sizeof(path), "%s/%s", dir, name);
            f = fopen(path, "rb");
            picsrc_file(&src, f);
            out.format = PICOUT_BGR;
            out.background = 0x204080;      /* R 0x80 G 0x40 B 0x20 */
            out.stride = w * 3;
            out.bits = bgr;
            r = pic_decode(&src, &out);
            fclose(f);
            CHECK(r == 0, "%s: decode from a file %d", name, r);
            for (i = 0; !r && i < w * h; i++)
            {
                const unsigned char *p = want + i * 4;
                unsigned a = p[3];
                int e[3];
                e[0] = (p[2] * a + 0x20 * (255 - a) + 127) / 255;
                e[1] = (p[1] * a + 0x40 * (255 - a) + 127) / 255;
                e[2] = (p[0] * a + 0x80 * (255 - a) + 127) / 255;
                if (abs(bgr[i * 3] - e[0]) > 1 || abs(bgr[i * 3 + 1] - e[1]) > 1 ||
                    abs(bgr[i * 3 + 2] - e[2]) > 1)
                {
                    bad = i;
                    break;
                }
            }
            CHECK(bad < 0, "%s: BGR pixel %d", name, bad);
            free(bgr);
        }
        /* written as PNG and read back */
        if (!r && want)
        {
            unsigned char *png, *back = malloc(w * h * 4);
            size_t plen;
            int alpha = 0, i;
            for (i = 0; i < w * h; i++)
                alpha |= want[i * 4 + 3] != 255;
            r = pic_encode_png(want, w, h, alpha, &png, &plen);
            CHECK(r == 0, "%s: encode %d", name, r);
            if (!r)
            {
                picsrc_memory(&src, png, plen);
                out.format = PICOUT_RGBA;
                out.stride = w * 4;
                out.bits = back;
                r = pic_decode(&src, &out);
                for (i = 0; i < w * h * 4 && !r; i++)
                {
                    if (back[i] != want[i] && want[(i / 4) * 4 + 3] != 0)
                        r = 1;
                }
                CHECK(r == 0 && out.alpha == alpha, "%s: PNG written and read back (%d)", name, r);
                free(png);
            }
            free(back);
        }
        free(bits);
        free(want);
        free(data);
    }
    fclose(lst);
    CHECK(n == 36, "%d pictures listed", n);
}

static void
test_scale(const char *dir)
{
    char path[512];
    size_t len;
    unsigned char *data, *bits;
    PICSRC src;
    PICOUT out;
    int r, x, y;

    snprintf(path, sizeof(path), "%s/big.png", dir);
    data = slurp(path, &len);
    picsrc_memory(&src, data, len);
    memset(&out, 0, sizeof(out));
    out.width = 100;
    out.height = 70;
    out.format = PICOUT_BGR;
    out.stride = 300;
    bits = malloc(300 * 70);
    out.bits = bits;
    r = pic_decode(&src, &out);
    CHECK(r == 0, "big.png scaled: %d", r);
    /* the top 600 rows, one color, are rows 0 to 59 */
    for (y = 0; y < 60; y++)
    {
        for (x = 0; x < 100; x++)
        {
            unsigned char *p = bits + y * 300 + x * 3;
            if (p[0] != 50 || p[1] != 100 || p[2] != 200)
            {
                CHECK(0, "big.png scaled: %d,%d is %d %d %d", x, y, p[2], p[1], p[0]);
                y = 60;
                break;
            }
        }
    }
    /* the gradient of blue at the bottom */
    CHECK(bits[65 * 300 + 0] < 8 && bits[65 * 300 + 99 * 3] > 247 &&
          abs(bits[65 * 300 + 50 * 3] - 128) < 4 && bits[65 * 300 + 50 * 3 + 2] == 0,
          "big.png scaled: gradient %d %d %d", bits[65 * 300], bits[65 * 300 + 50 * 3],
          bits[65 * 300 + 99 * 3]);
    free(bits);

    /* larger: pixels repeated */
    {
        unsigned char *small;
        int i;
        snprintf(path, sizeof(path), "%s/tiny9x1.png", dir);
        small = slurp(path, &len);
        picsrc_memory(&src, small, len);
        out.width = 27;
        out.height = 4;
        out.format = PICOUT_RGBA;
        out.stride = 27 * 4;
        bits = malloc(27 * 4 * 4);
        out.bits = bits;
        r = pic_decode(&src, &out);
        CHECK(r == 0, "tiny9x1 grown: %d", r);
        for (i = 0; i < 27 * 4 && !r; i++)
        {
            int sx = (i % 27) / 3;
            unsigned char *p = bits + (i / 27) * 108 + (i % 27) * 4;
            if (p[0] != ((sx * 40) & 255) || p[1] != 7 || p[2] != 200 || p[3] != 255)
            {
                CHECK(0, "tiny9x1 grown: pixel %d", i);
                break;
            }
        }
        free(bits);
        free(small);
    }

    {
        int w, h;
        pic_fit(1000, 700, 640, 480, 0, &w, &h);
        CHECK(w == 640 && h == 448, "fit 1000x700: %dx%d", w, h);
        pic_fit(300, 600, 640, 480, 0, &w, &h);
        CHECK(w == 240 && h == 480, "fit 300x600: %dx%d", w, h);
        pic_fit(100, 50, 640, 480, 0, &w, &h);
        CHECK(w == 100 && h == 50, "fit 100x50: %dx%d", w, h);
        pic_fit(100, 50, 640, 480, 1, &w, &h);
        CHECK(w == 640 && h == 320, "fit 100x50 grown: %dx%d", w, h);
    }
    free(data);
}

/* A JPEG of the host's libjpeg */
static unsigned char *
make_jpeg(int w, int h, int gray, size_t *len)
{
    struct jpeg_compress_struct ci;
    struct jpeg_error_mgr err;
    unsigned char *mem = NULL, *row;
    unsigned long size = 0;
    int x;

    ci.err = jpeg_std_error(&err);
    jpeg_create_compress(&ci);
    jpeg_mem_dest(&ci, &mem, &size);
    ci.image_width = w;
    ci.image_height = h;
    ci.input_components = gray ? 1 : 3;
    ci.in_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
    jpeg_set_defaults(&ci);
    jpeg_set_quality(&ci, 95, TRUE);
    jpeg_start_compress(&ci, TRUE);
    row = malloc(w * 3);
    while (ci.next_scanline < ci.image_height)
    {
        int y = ci.next_scanline;
        JSAMPROW rows[1];
        for (x = 0; x < w; x++)
        {
            int left = x < w / 2;
            if (gray)
            {
                row[x] = left ? 60 : 190;
            }
            else
            {
                row[x * 3] = y < h / 2 ? 230 : 20;
                row[x * 3 + 1] = left ? 40 : 160;
                row[x * 3 + 2] = 90;
            }
        }
        rows[0] = row;
        jpeg_write_scanlines(&ci, rows, 1);
    }
    jpeg_finish_compress(&ci);
    jpeg_destroy_compress(&ci);
    free(row);
    *len = size;
    return mem;
}

static int
near(int a, int b)
{
    return abs(a - b) <= 10;
}

static void
test_jpeg(const char *dir)
{
    size_t len;
    unsigned char *jpg = make_jpeg(2000, 1500, 0, &len), *bits;
    PICSRC src;
    PICOUT out;
    int type, w, h, r;
    char path[512];
    FILE *f;

    picsrc_memory(&src, jpg, len);
    r = pic_probe(&src, &type, &w, &h);
    CHECK(r == 0 && type == PIC_JPEG && w == 2000 && h == 1500, "JPEG probe %d %dx%d", r, w, h);
    memset(&out, 0, sizeof(out));
    out.width = 100;
    out.height = 75;
    out.format = PICOUT_RGBA;
    out.stride = 400;
    bits = malloc(400 * 75);
    out.bits = bits;
    r = pic_decode(&src, &out);
    CHECK(r == 0, "JPEG scaled: %d", r);
    /* the four quarters */
    CHECK(near(bits[(10 * 100 + 10) * 4], 230) && near(bits[(10 * 100 + 10) * 4 + 1], 40) &&
          near(bits[(10 * 100 + 10) * 4 + 2], 90), "JPEG top left %d %d %d",
          bits[(10 * 100 + 10) * 4], bits[(10 * 100 + 10) * 4 + 1], bits[(10 * 100 + 10) * 4 + 2]);
    CHECK(near(bits[(60 * 100 + 90) * 4], 20) && near(bits[(60 * 100 + 90) * 4 + 1], 160) &&
          bits[(60 * 100 + 90) * 4 + 3] == 255, "JPEG bottom right %d %d",
          bits[(60 * 100 + 90) * 4], bits[(60 * 100 + 90) * 4 + 1]);
    CHECK(!out.alpha, "JPEG opaque");
    free(bits);
    free(jpg);

    jpg = make_jpeg(64, 48, 1, &len);
    picsrc_memory(&src, jpg, len);
    out.width = 64;
    out.height = 48;
    out.format = PICOUT_BGR;
    out.stride = 64 * 3;
    bits = malloc(64 * 48 * 3);
    out.bits = bits;
    r = pic_decode(&src, &out);
    CHECK(r == 0 && near(bits[(20 * 64 + 5) * 3], 60) && near(bits[(20 * 64 + 60) * 3 + 2], 190),
          "gray JPEG %d: %d %d", r, bits[(20 * 64 + 5) * 3], bits[(20 * 64 + 60) * 3 + 2]);
    free(bits);
    /* kept for the presentation */
    snprintf(path, sizeof(path), "%s/small.jpg", dir);
    f = fopen(path, "wb");
    fwrite(jpg, 1, len, f);
    fclose(f);
    free(jpg);

    /* a damaged JPEG: an error, not a crash */
    jpg = make_jpeg(320, 240, 0, &len);
    picsrc_memory(&src, jpg, len / 3);
    out.width = 32;
    out.height = 24;
    out.stride = 32 * 3;
    bits = malloc(32 * 24 * 3);
    out.bits = bits;
    r = pic_decode(&src, &out);
    CHECK(r == 0 || r == PICERR_FORMAT, "a cut JPEG: %d", r);
    jpg[2] = 0;
    picsrc_memory(&src, jpg, len);
    CHECK(pic_decode(&src, &out) == PICERR_FORMAT, "not a JPEG");
    free(bits);
    free(jpg);
}

static int
same_slides(const DOC *a, const DOC *b)
{
    int i;
    if (a->count != b->count)
        return 0;
    for (i = 0; i < a->count; i++)
    {
        const SLIDE *x = &a->slides[i], *y = &b->slides[i];
        if (x->layout != y->layout || x->background != y->background || x->color != y->color ||
            x->bullets != y->bullets || wcscmp(slide_title(x), slide_title(y)) ||
            wcscmp(slide_text(x), slide_text(y)) || (x->picture < 0) != (y->picture < 0))
        {
            printf("slide %d differs\n", i);
            return 0;
        }
        if (x->picture >= 0 &&
            (a->pictures[x->picture].width != b->pictures[y->picture].width ||
             a->pictures[x->picture].height != b->pictures[y->picture].height ||
             a->pictures[x->picture].type != b->pictures[y->picture].type))
        {
            printf("slide %d: picture differs\n", i);
            return 0;
        }
    }
    return 1;
}

/* The picture of a slide decodes to its size */
static int
picture_ok(DOC *d, int slide)
{
    unsigned char *data, *bits;
    size_t len;
    PICSRC src;
    PICOUT out;
    PICTURE *p = &d->pictures[d->slides[slide].picture];
    int r = doc_picture_data(d, d->slides[slide].picture, &data, &len);
    if (r)
        return 0;
    picsrc_memory(&src, data, len);
    memset(&out, 0, sizeof(out));
    out.width = p->width;
    out.height = p->height;
    out.format = PICOUT_BGR;
    out.stride = p->width * 3;
    bits = malloc(out.stride * out.height);
    out.bits = bits;
    r = pic_decode(&src, &out);
    free(bits);
    free(data);
    return r == 0;
}

static void
test_doc(const char *dir, const char *outname)
{
    DOC d, e;
    wchar_t path[512], out[512];
    int i, pbig, pjpg, pbmp, r;
    SLIDE keep;

    for (i = 0; outname[i]; i++)
        out[i] = (wchar_t)outname[i];
    out[i] = 0;
    remove(outname);

    doc_init(&d);
    for (i = 0; i < 4; i++)
        CHECK(doc_insert(&d, i, NULL) == i, "insert %d", i);
    wpath(path, dir, "big.png");
    pbig = doc_add_picture(&d, path);
    CHECK(pbig >= 0 && d.pictures[pbig].type == PIC_PNG && d.pictures[pbig].width == 640 &&
          d.pictures[pbig].height == 448, "big.png inserted: %d", pbig);
    wpath(path, dir, "small.jpg");
    pjpg = doc_add_picture(&d, path);
    CHECK(pjpg >= 0 && d.pictures[pjpg].type == PIC_JPEG && d.pictures[pjpg].width == 64,
          "small.jpg kept: %d", pjpg);
    wpath(path, dir, "bmp24.bmp");
    pbmp = doc_add_picture(&d, path);
    CHECK(pbmp >= 0 && d.pictures[pbmp].type == PIC_PNG && d.pictures[pbmp].width == 13,
          "bmp24.bmp as PNG: %d", pbmp);
    wpath(path, dir, "bmprle.bmp");
    r = doc_add_picture(&d, path);
    CHECK(r == DOC_BADPICTURE, "bmprle.bmp refused: %d", r);
    wpath(path, dir, "list.txt");
    CHECK(doc_add_picture(&d, path) == DOC_BADPICTURE, "a text is no picture");
    wpath(path, dir, "nothing.png");
    CHECK(doc_add_picture(&d, path) == DOC_CANNOTOPEN, "a file missing");

    d.slides[0].layout = LAYOUT_TITLE;
    slide_set_title(&d.slides[0], L"A\x00e7\x00e3o \x2713 back\\slash");
    slide_set_text(&d.slides[0], L"Subtitle\r\nsecond line");
    d.slides[0].background = 0x502010;
    d.slides[1].picture = pbig;
    slide_set_title(&d.slides[1], L"Points");
    slide_set_text(&d.slides[1], L"First\r\n\tSecond\r\n\t\tThird \\t not a tab\r\n\r\nAfter a blank");
    d.slides[1].color = 0x0000C0;
    d.slides[2].layout = LAYOUT_PICTURE;
    d.slides[2].picture = pjpg;
    d.slides[2].bullets = 0;
    d.slides[3].picture = pbmp;
    slide_set_title(&d.slides[3], L"Line\r\nbreak");
    CHECK(!wcscmp(slide_title(&d.slides[3]), L"Line break"), "a title has no line breaks");
    CHECK(slide_text_color(&d.slides[0]) == 0xFFFFFF && slide_text_color(&d.slides[3]) == 0,
          "automatic colors");
    CHECK(picture_ok(&d, 1) && picture_ok(&d, 2) && picture_ok(&d, 3), "pictures in the temporary file");

    r = doc_save(&d, out);
    CHECK(r == DOC_OK, "save: %d", r);
    doc_init(&e);
    r = doc_load(&e, out);
    CHECK(r == DOC_OK && same_slides(&d, &e), "read back: %d", r);
    CHECK(r == DOC_OK && picture_ok(&e, 1) && picture_ok(&e, 2) && picture_ok(&e, 3),
          "pictures of the file");
    CHECK(!wcscmp(slide_text(&e.slides[1]),
                  L"First\n\tSecond\n\t\tThird \\t not a tab\n\nAfter a blank"),
          "text read back");
    CHECK(picture_ok(&d, 1) && !d.pictures[pbig].in_temp, "pictures moved to the file");

    /* saved again over itself, its pictures read from it */
    r = doc_save(&e, out);
    CHECK(r == DOC_OK, "saved again: %d", r);
    doc_free(&d);
    doc_init(&d);
    r = doc_load(&d, out);
    CHECK(r == DOC_OK && same_slides(&d, &e) && picture_ok(&d, 1), "read back again: %d", r);

    /* a slide deleted, saved, then brought back by an undo */
    slide_copy(&keep, &d.slides[1]);
    doc_delete(&d, 1);
    CHECK(d.count == 3, "deleted");
    r = doc_save(&d, out);
    CHECK(r == DOC_OK, "saved without it: %d", r);
    CHECK(doc_insert(&d, 1, &keep) == 1, "undo");
    slide_free(&keep);
    CHECK(picture_ok(&d, 1), "the picture of the slide undone");
    r = doc_save(&d, out);
    doc_free(&e);
    doc_init(&e);
    CHECK(r == DOC_OK && doc_load(&e, out) == DOC_OK && same_slides(&d, &e) && picture_ok(&e, 1),
          "saved with it again");

    /* not a presentation */
    wpath(path, dir, "big.png");
    CHECK(doc_load(&e, path) == DOC_BADFILE && e.count == 4, "a PNG is no presentation");
    doc_move(&e, 0, 3);
    CHECK(e.slides[3].layout == LAYOUT_TITLE && e.slides[0].picture >= 0, "moved");
    doc_free(&d);
    doc_free(&e);
}

int
main(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("usage: pictest <pictures> <out.slides>\n");
        return 2;
    }
    test_list(argv[1]);
    test_scale(argv[1]);
    test_jpeg(argv[1]);
    test_doc(argv[1], argv[2]);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
