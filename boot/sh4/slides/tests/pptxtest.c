/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: tests of pptx.c on the build host
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * As pictest.c (its cc line, ../pptx.c added, -ljpeg not needed but
 * picture.c wants it):
 *
 *   python3 mkpptx.py work
 *   cc ... -o pptxtest pptxtest.c ../pptx.c ../picture.c ../doc.c ... -ljpeg
 *   ./pptxtest work [other.pptx...]
 *
 * It writes a presentation of every layout as work/ours.pptx, reads it
 * back and compares each slide; reads work/foreign.pptx (mkpptx.py) and
 * checks what each of its slides becomes; then reads the other files
 * given (a presentation LibreOffice saved, say) and shows what they hold.
 */

#include <stdlib.h>
#include <string.h>
#include "slides.h"

static int failures, checks;

#define CHECK(c, ...) \
    do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
         printf(__VA_ARGS__); printf("\n"); } } while (0)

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

/* A picture file of a color, as a PNG */
static void
write_png(const char *dir, const char *name, int w, int h, unsigned char r, unsigned char g,
          unsigned char b, int alpha)
{
    unsigned char *rgba = malloc((size_t)w * h * 4), *png;
    size_t len;
    char path[512];
    FILE *f;
    int i;

    for (i = 0; i < w * h; i++)
    {
        rgba[i * 4] = r;
        rgba[i * 4 + 1] = (unsigned char)(g + (i % w) * 50 / w);
        rgba[i * 4 + 2] = b;
        rgba[i * 4 + 3] = alpha ? (unsigned char)(i % w * 255 / w) : 255;
    }
    if (pic_encode_png(rgba, w, h, alpha, &png, &len))
    {
        printf("cannot encode %s\n", name);
        exit(1);
    }
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "wb");
    fwrite(png, 1, len, f);
    fclose(f);
    free(png);
    free(rgba);
}

static void
show(const char *what, const DOC *d)
{
    int i;
    printf("%s: %d slides, %d pictures\n", what, d->count, d->npictures);
    for (i = 0; i < d->count; i++)
    {
        const SLIDE *s = &d->slides[i];
        const wchar_t *p;
        printf("  %d: layout %d bg %06lX color %s%06lX bullets %d picture %d", i + 1, s->layout,
               s->background, s->color == SLIDE_AUTO_COLOR ? "auto " : "",
               s->color == SLIDE_AUTO_COLOR ? 0 : s->color, s->bullets, s->picture);
        if (s->picture >= 0)
            printf(" (%dx%d)", d->pictures[s->picture].width, d->pictures[s->picture].height);
        printf("\n     title [%ls]\n     text [", slide_title(s));
        for (p = slide_text(s); *p; p++)
        {
            if (*p == '\n')
                printf("|");
            else if (*p == '\t')
                printf(">");
            else
                printf("%lc", (wint_t)*p);
        }
        printf("]\n");
    }
}

static int
same_text(const wchar_t *a, const wchar_t *b)
{
    return !wcscmp(a, b);
}

static void
add_slide(DOC *d, int layout, const wchar_t *title, const wchar_t *text, unsigned long bg,
          unsigned long color, int bullets, int picture)
{
    int i = doc_insert(d, d->count, NULL);
    SLIDE *s = &d->slides[i];
    s->layout = layout;
    s->background = bg;
    s->color = color;
    s->bullets = bullets;
    s->picture = picture;
    slide_set_title(s, title);
    slide_set_text(s, text);
}

/* The percent a fit callback gives: the title of slide 2 made smaller */
static int
fit_test(const SLIDE *s, int text)
{
    return (!text && wcsstr(slide_title(s), L"long")) ? 70 : 100;
}

static void
test_ours(const char *dir)
{
    DOC d, r;
    wchar_t path[512];
    int a, b, c, i, notes, lost, result;

    doc_init(&d);
    doc_init(&r);
    write_png(dir, "a.png", 320, 200, 200, 30, 30, 0);
    write_png(dir, "b.png", 1000, 750, 30, 120, 200, 1);
    write_png(dir, "c.png", 200, 300, 30, 200, 30, 1);
    wpath(path, dir, "a.png");
    a = doc_add_picture(&d, path);
    wpath(path, dir, "b.png");
    b = doc_add_picture(&d, path);
    wpath(path, dir, "c.png");
    c = doc_add_picture(&d, path);
    CHECK(a == 0 && b == 1 && c == 2, "pictures %d %d %d", a, b, c);
    CHECK(d.pictures[1].width == 640 && d.pictures[1].height == 480, "b made 640x480: %dx%d",
          d.pictures[1].width, d.pictures[1].height);

    add_slide(&d, LAYOUT_TITLE, L"The title & <more>", L"A subtitle\n\tat a level", 0xFFFFFF,
              SLIDE_AUTO_COLOR, 1, -1);
    add_slide(&d, LAYOUT_CONTENT, L"A long title", L"One\n\tTwo\n\t\tThree\n\n\t\t\t\tFive \"q\"",
              0x402010, SLIDE_AUTO_COLOR, 1, -1);
    add_slide(&d, LAYOUT_CONTENT, L"Text and a picture", L"Left\nside", 0xE0F0FF, 0x800000, 0, a);
    add_slide(&d, LAYOUT_PICTURE, L"A caption", NULL, 0x000000, SLIDE_AUTO_COLOR, 1, b);
    add_slide(&d, LAYOUT_PICTURE, NULL, NULL, 0x303030, SLIDE_AUTO_COLOR, 1, c);
    add_slide(&d, LAYOUT_TITLE, L"Title with a picture", L"\x00E7\x00E3o \x20AC \x4E2D", 0x00FFFF,
              0x0000FF, 1, a);
    add_slide(&d, LAYOUT_CONTENT, NULL, L"No title, no bullets", 0xFFFFFF, SLIDE_AUTO_COLOR, 0, -1);
    add_slide(&d, LAYOUT_CONTENT, NULL, NULL, 0xFFFFFF, SLIDE_AUTO_COLOR, 1, -1);

    wpath(path, dir, "ours.pptx");
    result = pptx_save(&d, path, fit_test);
    CHECK(result == DOC_OK, "pptx_save %d", result);
    /* again over the same file */
    result = pptx_save(&d, path, fit_test);
    CHECK(result == DOC_OK, "pptx_save again %d", result);
    result = pptx_load(&r, path, &notes, &lost);
    CHECK(result == DOC_OK, "pptx_load ours %d", result);
    if (result)
        return;
    show("ours.pptx", &r);
    CHECK(notes == 0 && lost == 0, "notes %x lost %d", notes, lost);
    CHECK(r.count == d.count, "count %d", r.count);
    for (i = 0; i < d.count && i < r.count; i++)
    {
        const SLIDE *x = &d.slides[i], *y = &r.slides[i];
        CHECK(x->layout == y->layout, "slide %d layout %d %d", i + 1, x->layout, y->layout);
        CHECK(x->background == y->background, "slide %d bg %06lX %06lX", i + 1, x->background,
              y->background);
        CHECK(x->color == y->color, "slide %d color %06lX %06lX", i + 1, x->color, y->color);
        if (x->layout == LAYOUT_CONTENT && x->text)
            CHECK(x->bullets == y->bullets, "slide %d bullets %d %d", i + 1, x->bullets, y->bullets);
        CHECK(same_text(slide_title(x), slide_title(y)), "slide %d title [%ls] [%ls]", i + 1,
              slide_title(x), slide_title(y));
        if (x->layout != LAYOUT_PICTURE)
            CHECK(same_text(slide_text(x), slide_text(y)), "slide %d text [%ls] [%ls]", i + 1,
                  slide_text(x), slide_text(y));
        CHECK((x->picture < 0) == (y->picture < 0), "slide %d picture %d %d", i + 1, x->picture,
              y->picture);
        if (x->picture >= 0 && y->picture >= 0)
        {
            CHECK(d.pictures[x->picture].width == r.pictures[y->picture].width &&
                  d.pictures[x->picture].height == r.pictures[y->picture].height,
                  "slide %d picture size", i + 1);
        }
    }
    /* the same picture on two slides: once in the file */
    CHECK(r.npictures == 3, "pictures read %d", r.npictures);
    {
        unsigned char *p1, *p2;
        size_t l1, l2;
        CHECK(doc_picture_data(&d, a, &p1, &l1) == DOC_OK, "data a");
        CHECK(doc_picture_data(&r, r.slides[2].picture, &p2, &l2) == DOC_OK, "data read a");
        CHECK(l1 == l2 && !memcmp(p1, p2, l1), "picture a kept as it is");
        free(p1);
        free(p2);
    }
    /* a .slides saved from what was read */
    wpath(path, dir, "ours.slides");
    CHECK(doc_save(&r, path) == DOC_OK, "doc_save of the pptx read");
    doc_free(&r);
    doc_free(&d);
}

static void
test_foreign(const char *dir)
{
    DOC r;
    wchar_t path[512];
    int notes, lost, result;
    const SLIDE *s;

    doc_init(&r);
    wpath(path, dir, "foreign.pptx");
    result = pptx_load(&r, path, &notes, &lost);
    CHECK(result == DOC_OK, "pptx_load foreign %d", result);
    if (result)
        return;
    show("foreign.pptx", &r);
    CHECK(notes == (PPTX_FOREIGN | PPTX_MORE_PICTURES | PPTX_PICTURES_LOST), "notes %x", notes);
    CHECK(lost == 1, "lost %d", lost);
    CHECK(r.count == 8, "count %d", r.count);
    if (r.count != 8)
        return;

    s = &r.slides[0];
    CHECK(s->layout == LAYOUT_TITLE, "1 layout %d", s->layout);
    CHECK(same_text(slide_title(s), L"Quarterly Review"), "1 title");
    CHECK(same_text(slide_text(s), L"Team & Results <2026>"), "1 text");
    CHECK(s->background == 0xFFFFFF && s->color == SLIDE_AUTO_COLOR, "1 colors");

    s = &r.slides[1];
    CHECK(s->layout == LAYOUT_CONTENT && s->bullets == 1, "2 layout %d bullets %d", s->layout,
          s->bullets);
    CHECK(same_text(slide_text(s), L"First point\n\tDetail one\n\tDetail two\n\tcontinued\nSecond point"),
          "2 text");
    CHECK(s->color == 0x404040, "2 color %06lX (tx1, lumMod and lumOff)", s->color);

    s = &r.slides[2];
    CHECK(s->background == 0xC47244, "3 bg %06lX (accent1)", s->background);
    CHECK(s->color == SLIDE_AUTO_COLOR, "3 color %06lX", s->color);

    s = &r.slides[3];
    CHECK(s->layout == LAYOUT_PICTURE && s->picture >= 0, "4 layout %d picture %d", s->layout,
          s->picture);
    CHECK(s->picture >= 0 && r.pictures[s->picture].width == 320, "4 picture size");
    CHECK(same_text(slide_title(s), L"A caption"), "4 title");

    s = &r.slides[4];
    CHECK(s->layout == LAYOUT_PICTURE && !s->title, "5 layout %d", s->layout);
    CHECK(s->picture >= 0 && r.pictures[s->picture].width == 640 &&
          r.pictures[s->picture].height == 480, "5 picture made 640x480");

    s = &r.slides[5];
    CHECK(s->layout == LAYOUT_CONTENT && s->picture < 0, "6 layout %d picture %d", s->layout,
          s->picture);
    CHECK(same_text(slide_title(s), L"Mixed"), "6 title");
    CHECK(same_text(slide_text(s), L"Fallback text\nIn a group\nA | B\nC | D"), "6 text [%ls]",
          slide_text(s));
    CHECK(s->bullets == 0, "6 bullets %d", s->bullets);

    s = &r.slides[6];
    CHECK(s->background == 0x202020 && s->color == SLIDE_AUTO_COLOR, "7 colors %06lX %06lX",
          s->background, s->color);
    CHECK(s->bullets == 0, "7 bullets %d (buNone)", s->bullets);

    s = &r.slides[7];
    CHECK(s->background == 0x0000FF, "8 bg %06lX (the gradient's first)", s->background);

    /* the 4 and 5 pictures shared by 4 and 6 (image1): read once */
    CHECK(r.npictures == 2, "pictures %d", r.npictures);
    doc_free(&r);
}

static void
test_other(const char *file)
{
    DOC r;
    wchar_t path[512];
    int notes, lost, result;
    size_t i;

    doc_init(&r);
    for (i = 0; file[i] && i < 511; i++)
        path[i] = (wchar_t)(unsigned char)file[i];
    path[i] = 0;
    result = pptx_load(&r, path, &notes, &lost);
    CHECK(result == DOC_OK, "pptx_load %s %d", file, result);
    if (result == DOC_OK)
    {
        printf("notes %x, %d pictures lost\n", notes, lost);
        show(file, &r);
    }
    doc_free(&r);
}

int
main(int argc, char **argv)
{
    int i;
    if (argc < 2)
    {
        printf("pptxtest <dir> [other.pptx...]\n");
        return 2;
    }
    test_ours(argv[1]);
    test_foreign(argv[1]);
    for (i = 2; i < argc; i++)
        test_other(argv[i]);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
