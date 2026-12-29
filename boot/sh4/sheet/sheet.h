/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Spreadsheet: the sheet, its cells and their formulas
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * calc.c (cells, formulas, recalculation), file.c (the native format
 * and CSV) and xlsx.c (Excel workbooks, with minizip and zlib) are plain
 * C on wchar_t: tests/calctest.c builds them on the host. main.c is the
 * Win32 program.
 */

#pragma once

#include <stdio.h>
#include <wchar.h>

#define SHEET_ROWS      1024
#define SHEET_COLS      64          /* A to BL */
#define SHEET_MAX_INPUT 1024        /* characters of what is typed in a cell */
#define SHEET_DEFAULT_WIDTH 72      /* pixels of a column */

/* Value types */
enum { V_EMPTY, V_NUM, V_STR, V_BOOL, V_ERR };

/* Error values, as their text in sheet_error_text */
enum
{
    E_DIV0 = 1,     /* #DIV/0! */
    E_VALUE,        /* #VALUE! */
    E_REF,          /* #REF! */
    E_NAME,         /* #NAME? */
    E_NUM,          /* #NUM! */
    E_NA,           /* #N/A */
    E_CIRC,         /* #CIRC!: a circular reference */
    E_ERROR,        /* #ERROR!: a formula that does not parse */
    E_LAST = E_ERROR
};

typedef struct VALUE
{
    int type;
    int err;            /* V_ERR */
    double num;         /* V_NUM; V_BOOL: 0 or 1 */
    wchar_t *str;       /* V_STR, owned */
} VALUE;

/* Horizontal alignment */
enum { ALIGN_GENERAL, ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };
#define DECIMALS_GENERAL (-1)
#define DECIMALS_MAX     10

typedef struct FORMAT
{
    unsigned char bold;
    unsigned char italic;
    unsigned char align;
    unsigned char percent;      /* shown times 100 with a % sign */
    signed char decimals;       /* DECIMALS_GENERAL, or 0 to DECIMALS_MAX */
} FORMAT;

typedef struct NODE NODE;

typedef struct CELL
{
    wchar_t *input;     /* what was typed; NULL for a cell with a format only */
    NODE *expr;         /* the parsed formula of an input starting with = */
    int formula;        /* the input is a formula (expr NULL: it does not parse) */
    VALUE value;        /* the constant, or the result of the formula */
    FORMAT format;
    unsigned gen;       /* recalculation in which value became final */
    unsigned char busy; /* being calculated (circular references) */
} CELL;

typedef struct SHEET
{
    CELL **rows[SHEET_ROWS];    /* each NULL or SHEET_COLS cell pointers */
    int colwidth[SHEET_COLS];   /* pixels, 0 for the default */
    unsigned gen;
    int depth;
    unsigned deferred;
} SHEET;

/* What undo, the clipboard and fill keep of a cell */
typedef struct CELLSNAP
{
    int present;
    wchar_t *input;
    FORMAT format;
} CELLSNAP;

/* calc.c */
void sheet_init(SHEET *s);
void sheet_clear(SHEET *s);
CELL *sheet_get(const SHEET *s, int r, int c);
void sheet_set_input(SHEET *s, int r, int c, const wchar_t *text);
void sheet_set_format(SHEET *s, int r, int c, const FORMAT *f);
void sheet_clear_cell(SHEET *s, int r, int c);
void sheet_clear_content(SHEET *s, int r, int c);
int sheet_format_is_default(const FORMAT *f);
void sheet_recalc(SHEET *s);
void sheet_extent(const SHEET *s, int *rows, int *cols);
void sheet_value_text(const VALUE *v, const FORMAT *f, int precision,
                      wchar_t *buf, int size);
const wchar_t *sheet_error_text(int code);
int sheet_formula_error(const wchar_t *input);
int sheet_formula_known(const wchar_t *input);
wchar_t *sheet_shift_formula(const wchar_t *input, int dr, int dc);
void sheet_insert(SHEET *s, int isrow, int at, int count);
void sheet_delete(SHEET *s, int isrow, int at, int count);
void sheet_col_name(int c, wchar_t *buf);
int sheet_parse_col(const wchar_t *text, int len);
int sheet_parse_ref(const wchar_t *text, int *r, int *c);
int sheet_parse_number(const wchar_t *text, double *out, int *percent);
void sheet_snap(const SHEET *s, int r, int c, CELLSNAP *snap);
void sheet_unsnap(SHEET *s, int r, int c, const CELLSNAP *snap);
void sheet_snap_free(CELLSNAP *snap);
wchar_t *sheet_strdup(const wchar_t *text);

/* file.c: 0 on success */
int sheet_save_native(const SHEET *s, FILE *f);
int sheet_load_native(SHEET *s, FILE *f);
int sheet_save_csv(const SHEET *s, FILE *f);
int sheet_load_csv(SHEET *s, FILE *f, int *truncated);

/* xlsx.c: 0 on success; the notes of a workbook read */
#define XLSX_TRUNCATED      1   /* cells past row 1024 or column BL left out */
#define XLSX_MORE_SHEETS    2   /* the first worksheet only was read */
#define XLSX_VALUES_KEPT    4   /* formulas read as the values saved with them */
int sheet_save_xlsx(const SHEET *s, FILE *f);
int sheet_load_xlsx(SHEET *s, FILE *f, int *notes, int *kept);
