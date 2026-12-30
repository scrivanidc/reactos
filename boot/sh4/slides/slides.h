/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: the slides, their file and their pictures
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * doc.c holds the slides and reads and writes the presentation file;
 * picture.c reads PNG, JPEG and BMP pictures and writes PNG. Neither uses
 * the Win32 API (but for the temporary file of doc.c), so both are tested
 * on the build host (tests/). render.c and main.c are the program.
 */

#pragma once

#include <stdio.h>
#include <stddef.h>
#include <wchar.h>

/* A slide is drawn on 640 by 480 units, the pixels of the Dreamcast's
   screen: a full screen show draws them one to one */
#define SLIDE_W             640
#define SLIDE_H             480

#define MAX_SLIDES          999
#define MAX_TITLE           256     /* characters */
#define MAX_TEXT            8192
#define MAX_LEVEL           4       /* indent levels of a paragraph: tabs */

/* A picture is kept at most this large: no layout shows it larger */
#define PICTURE_MAX_W       SLIDE_W
#define PICTURE_MAX_H       SLIDE_H

enum
{
    LAYOUT_TITLE,           /* the title and a subtitle, centered */
    LAYOUT_CONTENT,         /* the title at the top, the text and the picture */
    LAYOUT_PICTURE,         /* the picture on the whole slide, the title a caption */
    LAYOUT_COUNT
};

#define SLIDE_AUTO_COLOR    0xFFFFFFFFul    /* black or white by the background */

typedef struct SLIDE
{
    int layout;
    unsigned long background;   /* 0x00BBGGRR, a COLORREF */
    unsigned long color;        /* the text, or SLIDE_AUTO_COLOR */
    int bullets;                /* the paragraphs of LAYOUT_CONTENT have bullets */
    wchar_t *title;             /* malloc'ed, NULL for none */
    wchar_t *text;              /* malloc'ed, NULL for none: paragraphs
                                   separated by \n, the tabs that start one
                                   its level */
    int picture;                /* in DOC.pictures, or -1 */
} SLIDE;

enum
{
    PIC_NONE,
    PIC_PNG,
    PIC_JPEG,
    PIC_BMP
};

typedef struct PICTURE
{
    int type;                   /* PIC_PNG or PIC_JPEG */
    int width, height;
    int in_temp;                /* in the temporary file, else in DOC.path */
    char name[32];              /* its entry in DOC.path */
    long offset, length;        /* in the temporary file */
} PICTURE;

typedef struct DOC
{
    SLIDE *slides;
    int count, cap;
    PICTURE *pictures;          /* never removed: undo may bring a slide back */
    int npictures, piccap;
    wchar_t path[260];          /* the file of the pictures not in_temp */
    FILE *temp;                 /* the pictures inserted since */
    wchar_t temppath[260];
    long templen;
} DOC;

/* Errors */
#define DOC_OK              0
#define DOC_BADFILE         -1      /* not a presentation, or damaged */
#define DOC_NOMEMORY        -2
#define DOC_TOOLARGE        -3
#define DOC_CANNOTOPEN      -4
#define DOC_CANNOTWRITE     -5
#define DOC_BADPICTURE      -6      /* not a PNG, JPEG or BMP picture, or damaged */

void doc_init(DOC *d);
void doc_free(DOC *d);
void slide_init(SLIDE *s);
void slide_free(SLIDE *s);
int slide_copy(SLIDE *to, const SLIDE *from);
/* Set from what an edit control holds (CR LF lines): 0, or -1 without memory */
int slide_set_title(SLIDE *s, const wchar_t *title);
int slide_set_text(SLIDE *s, const wchar_t *text);
const wchar_t *slide_title(const SLIDE *s);
const wchar_t *slide_text(const SLIDE *s);
unsigned long slide_text_color(const SLIDE *s);

/* Where a slide's title, text and picture go, in units: what render.c
   draws and pptx.c writes */
typedef struct SLIDE_BOX
{
    int left, top, right, bottom;
} SLIDE_BOX;

typedef struct SLIDE_BOXES
{
    SLIDE_BOX title, text, picture;
    int title_valign;           /* 0 top, 1 center, 2 bottom */
    int title_center, text_center;
    int title_size;             /* units, bold */
    const int *text_sizes;      /* by level */
    int text_bullets;
    int grow;                   /* the picture may be shown larger than it is */
    int show_text;
    int rule;                   /* a rule under the title, at RULE_Y */
} SLIDE_BOXES;

#define RULE_Y              100
#define LEVEL_INDENT        30      /* units of a level of a paragraph */
#define BULLET_SPACE        0.9     /* of the size: from a bullet to its text */
#define PARAGRAPH_GAP       0.3     /* of the size: before a paragraph but the first */

void slide_layout(const SLIDE *s, SLIDE_BOXES *b);

/* The index of the new slide, -1 without memory */
int doc_insert(DOC *d, int at, const SLIDE *like);
void doc_delete(DOC *d, int at);
void doc_move(DOC *d, int from, int to);

int doc_load(DOC *d, const wchar_t *path);
int doc_save(DOC *d, const wchar_t *path);

/* A picture of a file put in the presentation: its index, else an error.
   It is kept as it is, a PNG or JPEG that fits PICTURE_MAX_W by
   PICTURE_MAX_H, or made smaller and written as a PNG. */
int doc_add_picture(DOC *d, const wchar_t *path);
/* Its bytes, malloc'ed */
int doc_picture_data(DOC *d, int picture, unsigned char **data, size_t *length);

/* PowerPoint presentations (.pptx, pptx.c) ---------------------------------- */

/* What pptx_load could not keep */
#define PPTX_FOREIGN        0x01    /* made by another program (not this one) */
#define PPTX_MORE_PICTURES  0x02    /* slides with more pictures: the largest kept */
#define PPTX_PICTURES_LOST  0x04    /* pictures of a kind not read (EMF, GIF, SVG...) */
#define PPTX_MORE_SLIDES    0x08    /* more than MAX_SLIDES */

/* The percent of its size a slide's title (text 0) or text (1) is drawn
   at to fit its box */
typedef int (*PPTX_FIT)(const SLIDE *s, int text);

/* The titles, text, one picture and the colors of each slide */
int pptx_load(DOC *d, const wchar_t *path, int *notes, int *lost);
/* fit NULL: the text at its size */
int pptx_save(DOC *d, const wchar_t *path, PPTX_FIT fit);

/* Pictures ---------------------------------------------------------------- */

typedef struct PICSRC
{
    FILE *f;                    /* the picture in a file, from its start */
    long base;
    const unsigned char *mem;   /* or in memory */
    size_t len, pos;
} PICSRC;

#define PICERR_FORMAT       -1      /* not a picture known, or damaged */
#define PICERR_MEMORY       -2
#define PICERR_TOOLARGE     -3
#define PICERR_UNSUPPORTED  -4      /* a kind of the format not read */

/* What decoding gives */
#define PICOUT_RGBA         0       /* 4 bytes a pixel, R G B A */
#define PICOUT_BGR          1       /* 3 bytes a pixel, B G R (a DIB), on a background */

typedef struct PICOUT
{
    int width, height;          /* the size wanted: the picture is scaled to it */
    int format;
    unsigned long background;   /* 0x00BBGGRR, for PICOUT_BGR */
    unsigned char *bits;        /* rows from the top */
    long stride;
    int alpha;                  /* set: a pixel of the picture is not opaque */
} PICOUT;

void picsrc_file(PICSRC *src, FILE *f);
void picsrc_memory(PICSRC *src, const unsigned char *data, size_t len);

/* The kind and size of a picture */
int pic_probe(PICSRC *src, int *type, int *width, int *height);
/* The picture scaled to out->width by out->height */
int pic_decode(PICSRC *src, PICOUT *out);
/* RGBA pixels as a PNG, malloc'ed */
int pic_encode_png(const unsigned char *rgba, int width, int height, int alpha,
                   unsigned char **png, size_t *length);
/* The size of a picture of width by height in a box, its proportions
   kept; never larger than it is when !grow */
void pic_fit(int width, int height, int boxw, int boxh, int grow, int *w, int *h);

/* UTF-8 ------------------------------------------------------------------- */

/* The UTF-16 (or UTF-32) of UTF-8 text, malloc'ed; NULL without memory */
wchar_t *utf8_to_wide(const char *s, size_t len);
/* The UTF-8 of wide text, malloc'ed */
char *wide_to_utf8(const wchar_t *s);
