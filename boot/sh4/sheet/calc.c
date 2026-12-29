/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Spreadsheet: cells, formulas and recalculation
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The formulas are those of the common spreadsheets: =SUM(A1:B3)*2,
 * $A$1 references, the operators + - * / ^ & % and the comparisons,
 * ";" accepted for "," between arguments. A formula is parsed once, when
 * it is typed; a recalculation evaluates each formula cell at most once,
 * the cells it references first, and finds circular references (#CIRC!).
 * A chain of references deeper than MAX_DEPTH is not followed further in
 * one pass: the cell is left for the next pass, which starts from the
 * cells already done (the stack of a program is 512 KB).
 *
 * Copy, fill and the insertion or deletion of rows and columns rewrite
 * the references of the formula text (rewrite), leaving the rest of it
 * as typed.
 */

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wctype.h>
#include "sheet.h"

#ifdef _WIN32
#define fmt_snprintf _snprintf
#else
#define fmt_snprintf snprintf
#endif

#define MAX_DEPTH       100     /* cells followed in one pass */
#define MAX_NESTING     64      /* parentheses and operators of a formula */
#define MAX_PASSES      1000

/* Nodes of a parsed formula */
enum { N_NUM, N_STR, N_BOOL, N_ERR, N_REF, N_RANGE, N_UNARY, N_BIN, N_FUNC };

/* Operators beyond their own character */
enum { OP_NE = 256, OP_LE, OP_GE };

struct NODE
{
    int kind;
    int op;
    int err;
    double num;
    wchar_t *str;
    int r1, c1, r2, c2;
    int func;
    int nargs;
    struct NODE **args;
    struct NODE *a, *b;
};

/* Tokens */
enum { T_END, T_NUM, T_STR, T_REF, T_NAME, T_ERRLIT, T_OP, T_LP, T_RP, T_SEP,
       T_COLON, T_BAD };

typedef struct TOKEN
{
    int type, pos, len;
    double num;
    int op, err;
    int r, c, absr, absc, valid;
} TOKEN;

static const wchar_t *const error_texts[] =
{
    L"", L"#DIV/0!", L"#VALUE!", L"#REF!", L"#NAME?", L"#NUM!", L"#N/A",
    L"#CIRC!", L"#ERROR!"
};

static const VALUE circular_value = { V_ERR, E_CIRC, 0, NULL };
static const VALUE empty_value = { V_EMPTY, 0, 0, NULL };

const wchar_t *
sheet_error_text(int code)
{
    if (code < 1 || code > E_LAST)
        code = E_ERROR;
    return error_texts[code];
}

wchar_t *
sheet_strdup(const wchar_t *text)
{
    size_t len = wcslen(text) + 1;
    wchar_t *copy = malloc(len * sizeof(wchar_t));
    if (copy)
        memcpy(copy, text, len * sizeof(wchar_t));
    return copy;
}

static int
is_letter(wchar_t ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

static int
is_digit(wchar_t ch)
{
    return ch >= '0' && ch <= '9';
}

static int
is_finite(double x)
{
    return x == x && x - x == 0.0;
}

/* Case-insensitive comparison of n characters */
static int
text_ncompare(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; n--, a++, b++)
    {
        wint_t ca = towupper(*a), cb = towupper(*b);
        if (ca != cb)
            return ca < cb ? -1 : 1;
        if (!ca)
            break;
    }
    return 0;
}

static int
text_compare(const wchar_t *a, const wchar_t *b)
{
    return text_ncompare(a, b, (size_t)-1);
}

/* Values ------------------------------------------------------------------ */

static void
val_free(VALUE *v)
{
    free(v->str);
    *v = empty_value;
}

static void
val_num(VALUE *v, double x)
{
    v->type = V_NUM;
    v->err = 0;
    v->num = x;
    v->str = NULL;
}

static void
val_bool(VALUE *v, int b)
{
    v->type = V_BOOL;
    v->err = 0;
    v->num = b ? 1 : 0;
    v->str = NULL;
}

static void
val_err(VALUE *v, int code)
{
    v->type = V_ERR;
    v->err = code;
    v->num = 0;
    v->str = NULL;
}

/* Takes text, which may be NULL (out of memory: an empty text) */
static void
val_str_take(VALUE *v, wchar_t *text)
{
    v->type = V_STR;
    v->err = 0;
    v->num = 0;
    v->str = text;
    if (!v->str)
        v->str = calloc(1, sizeof(wchar_t));
    if (!v->str)
        val_err(v, E_VALUE);
}

static void
val_str(VALUE *v, const wchar_t *text)
{
    val_str_take(v, sheet_strdup(text));
}

static void
val_copy(VALUE *dst, const VALUE *src)
{
    *dst = *src;
    if (src->type == V_STR)
        val_str(dst, src->str);
}

/* Number text ------------------------------------------------------------- */

/* A number as the general format shows it, with at most precision
   significant digits */
static void
number_text(double x, int precision, char *buf, int size)
{
    char *e;

    if (x == 0)
        x = 0;      /* no -0 */
    if (x == floor(x) && fabs(x) < 1e15 &&
        (precision >= 15 || fabs(x) < pow(10, precision)))
    {
        fmt_snprintf(buf, size, "%.0f", x);
    }
    else
    {
        fmt_snprintf(buf, size, "%.*g", precision, x);
    }
    buf[size - 1] = 0;

    /* 1.5e+020 (msvcrt) or 1.5e+20 as 1.5E+20 */
    e = strchr(buf, 'e');
    if (e)
    {
        char *digits = e + 1, *p;
        *e = 'E';
        if (*digits == '+' || *digits == '-')
            digits++;
        p = digits;
        while (*p == '0' && p[1])
            p++;
        memmove(digits, p, strlen(p) + 1);
    }
}

/* x rounded to 15 significant digits, as shown: 2.675 is 2.67499999...
   in binary, and 2.68 when rounded to 2 decimals */
static double
round15(double x)
{
    char buf[40];
    fmt_snprintf(buf, sizeof(buf), "%.15g", x);
    buf[sizeof(buf) - 1] = 0;
    return strtod(buf, NULL);
}

static void
widen(const char *src, wchar_t *dst, int size)
{
    int i;
    for (i = 0; src[i] && i < size - 1; i++)
        dst[i] = (wchar_t)(unsigned char)src[i];
    dst[i] = 0;
}

void
sheet_value_text(const VALUE *v, const FORMAT *f, int precision, wchar_t *buf, int size)
{
    char text[400];
    double x;

    if (size <= 0)
        return;
    buf[0] = 0;
    if (precision <= 0)
        precision = 10;

    switch (v->type)
    {
    case V_NUM:
        x = v->num;
        if (f && f->percent)
            x *= 100;
        if (f && f->decimals >= 0 && fabs(x) < 1e15)
        {
            x = round15(x);
            fmt_snprintf(text, sizeof(text) - 2, "%.*f", f->decimals, x);
            text[sizeof(text) - 3] = 0;
            /* no -0.00 */
            if (text[0] == '-' && strspn(text + 1, "0.") == strlen(text + 1))
                memmove(text, text + 1, strlen(text));
        }
        else
        {
            number_text(x, precision, text, sizeof(text) - 2);
        }
        if (f && f->percent)
            strcat(text, "%");
        widen(text, buf, size);
        break;
    case V_STR:
        wcsncpy(buf, v->str, size - 1);
        buf[size - 1] = 0;
        break;
    case V_BOOL:
        wcsncpy(buf, v->num ? L"TRUE" : L"FALSE", size - 1);
        buf[size - 1] = 0;
        break;
    case V_ERR:
        wcsncpy(buf, sheet_error_text(v->err), size - 1);
        buf[size - 1] = 0;
        break;
    }
}

/* Number input: [+-]digits[.digits][E[+-]digits][%], blanks around;
   returns 1 for a number */
int
sheet_parse_number(const wchar_t *text, double *out, int *percent)
{
    char buf[80];
    int i = 0, n = 0, digits = 0;

    *percent = 0;
    while (text[i] == ' ')
        i++;
    if (text[i] == '+' || text[i] == '-')
        buf[n++] = (char)text[i++];
    while (is_digit(text[i]) && n < 70)
    {
        buf[n++] = (char)text[i++];
        digits++;
    }
    if (text[i] == '.' && n < 70)
    {
        buf[n++] = (char)text[i++];
        while (is_digit(text[i]) && n < 70)
        {
            buf[n++] = (char)text[i++];
            digits++;
        }
    }
    if (!digits)
        return 0;
    if ((text[i] == 'e' || text[i] == 'E') && n < 70)
    {
        int j = i + 1, m = n;
        buf[m++] = 'e';
        if (text[j] == '+' || text[j] == '-')
            buf[m++] = (char)text[j++];
        if (!is_digit(text[j]))
            return 0;
        while (is_digit(text[j]) && m < 78)
            buf[m++] = (char)text[j++];
        i = j;
        n = m;
    }
    if (text[i] == '%')
    {
        *percent = 1;
        i++;
    }
    while (text[i] == ' ')
        i++;
    if (text[i])
        return 0;
    buf[n] = 0;
    *out = strtod(buf, NULL);
    if (*percent)
        *out /= 100;
    return is_finite(*out);
}

/* Cell names -------------------------------------------------------------- */

void
sheet_col_name(int c, wchar_t *buf)
{
    if (c < 26)
    {
        buf[0] = (wchar_t)('A' + c);
        buf[1] = 0;
    }
    else
    {
        buf[0] = (wchar_t)('A' + c / 26 - 1);
        buf[1] = (wchar_t)('A' + c % 26);
        buf[2] = 0;
    }
}

/* The column of letters (len of them), or -1 */
int
sheet_parse_col(const wchar_t *text, int len)
{
    int c = 0, i;
    if (len < 1 || len > 3)
        return -1;
    for (i = 0; i < len; i++)
    {
        if (!is_letter(text[i]))
            return -1;
        c = c * 26 + (towupper(text[i]) - 'A' + 1);
    }
    return c - 1 < SHEET_COLS ? c - 1 : -1;
}

/* text is [$]letters[$]digits for len characters */
static int
parse_ref_token(const wchar_t *s, int len, TOKEN *t)
{
    int i = 0, start, letters, r = 0, digits = 0;

    t->absc = t->absr = 0;
    if (i < len && s[i] == '$')
    {
        t->absc = 1;
        i++;
    }
    start = i;
    while (i < len && is_letter(s[i]))
        i++;
    letters = i - start;
    if (letters < 1 || letters > 3)
        return 0;
    if (i < len && s[i] == '$')
    {
        t->absr = 1;
        i++;
    }
    while (i < len && is_digit(s[i]))
    {
        if (digits < 8)
            r = r * 10 + (s[i] - '0');
        i++;
        digits++;
    }
    if (!digits || i != len)
        return 0;
    t->c = sheet_parse_col(s + start, letters);
    t->r = r - 1;
    t->valid = t->c >= 0 && digits <= 7 && t->r >= 0 && t->r < SHEET_ROWS;
    return 1;
}

/* "B12" (with or without $): returns 1 and the row and column */
int
sheet_parse_ref(const wchar_t *text, int *r, int *c)
{
    TOKEN t;
    if (!parse_ref_token(text, (int)wcslen(text), &t) || !t.valid)
        return 0;
    *r = t.r;
    *c = t.c;
    return 1;
}

/* Lexer ------------------------------------------------------------------- */

static int
scan_number(const wchar_t *s, int pos)
{
    int i = pos, digits = 0;

    while (is_digit(s[i]))
    {
        i++;
        digits++;
    }
    if (s[i] == '.')
    {
        i++;
        while (is_digit(s[i]))
        {
            i++;
            digits++;
        }
    }
    if (!digits)
        return 0;
    if (s[i] == 'e' || s[i] == 'E')
    {
        int j = i + 1;
        if (s[j] == '+' || s[j] == '-')
            j++;
        if (is_digit(s[j]))
        {
            while (is_digit(s[j]))
                j++;
            i = j;
        }
    }
    return i - pos;
}

static double
token_number(const wchar_t *s, int len)
{
    char buf[64];
    int i;
    if (len > 63)
        len = 63;
    for (i = 0; i < len; i++)
        buf[i] = (char)s[i];
    buf[len] = 0;
    return strtod(buf, NULL);
}

static void
lex(const wchar_t *s, int pos, TOKEN *t)
{
    wchar_t ch;
    int n;

    while (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')
        pos++;
    memset(t, 0, sizeof(*t));
    t->pos = pos;
    ch = s[pos];
    if (!ch)
    {
        t->type = T_END;
        return;
    }

    n = scan_number(s, pos);
    if (n > 0)
    {
        t->type = T_NUM;
        t->len = n;
        t->num = token_number(s + pos, n);
        return;
    }

    if (ch == '"')
    {
        int i = pos + 1;
        for (;;)
        {
            if (!s[i])
            {
                t->type = T_BAD;
                t->len = i - pos;
                return;
            }
            if (s[i] == '"')
            {
                if (s[i + 1] == '"')
                {
                    i += 2;
                    continue;
                }
                i++;
                break;
            }
            i++;
        }
        t->type = T_STR;
        t->len = i - pos;
        return;
    }

    if (ch == '#')
    {
        int code;
        for (code = 1; code <= E_LAST; code++)
        {
            const wchar_t *e = sheet_error_text(code);
            size_t len = wcslen(e);
            if (!text_ncompare(s + pos, e, len))
            {
                t->type = T_ERRLIT;
                t->err = code;
                t->len = (int)len;
                return;
            }
        }
        t->type = T_BAD;
        t->len = 1;
        return;
    }

    if (is_letter(ch) || ch == '$' || ch == '_')
    {
        int i = pos, j, dollar = 0;
        while (is_letter(s[i]) || is_digit(s[i]) || s[i] == '$' || s[i] == '_' || s[i] == '.')
        {
            if (s[i] == '$')
                dollar = 1;
            i++;
        }
        t->len = i - pos;
        j = i;
        while (s[j] == ' ')
            j++;
        if (s[j] != '(' && parse_ref_token(s + pos, t->len, t))
        {
            t->type = T_REF;
            return;
        }
        t->type = dollar ? T_BAD : T_NAME;
        return;
    }

    t->len = 1;
    t->type = T_OP;
    switch (ch)
    {
    case '(': t->type = T_LP; break;
    case ')': t->type = T_RP; break;
    case ',': case ';': t->type = T_SEP; break;
    case ':': t->type = T_COLON; break;
    case '+': case '-': case '*': case '/': case '^': case '&': case '%': case '=':
        t->op = ch;
        break;
    case '<':
        t->op = '<';
        if (s[pos + 1] == '=')
        {
            t->op = OP_LE;
            t->len = 2;
        }
        else if (s[pos + 1] == '>')
        {
            t->op = OP_NE;
            t->len = 2;
        }
        break;
    case '>':
        t->op = '>';
        if (s[pos + 1] == '=')
        {
            t->op = OP_GE;
            t->len = 2;
        }
        break;
    default:
        t->type = T_BAD;
        break;
    }
}

/* Functions --------------------------------------------------------------- */

typedef void (*FUNCIMPL)(SHEET *s, NODE **args, int n, VALUE *out);

static void fn_abs(SHEET *, NODE **, int, VALUE *);
static void fn_and(SHEET *, NODE **, int, VALUE *);
static void fn_average(SHEET *, NODE **, int, VALUE *);
static void fn_concatenate(SHEET *, NODE **, int, VALUE *);
static void fn_count(SHEET *, NODE **, int, VALUE *);
static void fn_counta(SHEET *, NODE **, int, VALUE *);
static void fn_if(SHEET *, NODE **, int, VALUE *);
static void fn_int(SHEET *, NODE **, int, VALUE *);
static void fn_left(SHEET *, NODE **, int, VALUE *);
static void fn_len(SHEET *, NODE **, int, VALUE *);
static void fn_lower(SHEET *, NODE **, int, VALUE *);
static void fn_max(SHEET *, NODE **, int, VALUE *);
static void fn_mid(SHEET *, NODE **, int, VALUE *);
static void fn_min(SHEET *, NODE **, int, VALUE *);
static void fn_mod(SHEET *, NODE **, int, VALUE *);
static void fn_not(SHEET *, NODE **, int, VALUE *);
static void fn_or(SHEET *, NODE **, int, VALUE *);
static void fn_pi(SHEET *, NODE **, int, VALUE *);
static void fn_power(SHEET *, NODE **, int, VALUE *);
static void fn_right(SHEET *, NODE **, int, VALUE *);
static void fn_round(SHEET *, NODE **, int, VALUE *);
static void fn_sqrt(SHEET *, NODE **, int, VALUE *);
static void fn_sum(SHEET *, NODE **, int, VALUE *);
static void fn_trim(SHEET *, NODE **, int, VALUE *);
static void fn_upper(SHEET *, NODE **, int, VALUE *);

static const struct
{
    const wchar_t *name;
    int minargs, maxargs;
    FUNCIMPL impl;
} functions[] =
{
    { L"ABS", 1, 1, fn_abs },
    { L"AND", 1, 255, fn_and },
    { L"AVERAGE", 1, 255, fn_average },
    { L"CONCAT", 1, 255, fn_concatenate },
    { L"CONCATENATE", 1, 255, fn_concatenate },
    { L"COUNT", 1, 255, fn_count },
    { L"COUNTA", 1, 255, fn_counta },
    { L"IF", 2, 3, fn_if },
    { L"INT", 1, 1, fn_int },
    { L"LEFT", 1, 2, fn_left },
    { L"LEN", 1, 1, fn_len },
    { L"LOWER", 1, 1, fn_lower },
    { L"MAX", 1, 255, fn_max },
    { L"MID", 3, 3, fn_mid },
    { L"MIN", 1, 255, fn_min },
    { L"MOD", 2, 2, fn_mod },
    { L"NOT", 1, 1, fn_not },
    { L"OR", 1, 255, fn_or },
    { L"PI", 0, 0, fn_pi },
    { L"POWER", 2, 2, fn_power },
    { L"RIGHT", 1, 2, fn_right },
    { L"ROUND", 1, 2, fn_round },
    { L"SQRT", 1, 1, fn_sqrt },
    { L"SUM", 1, 255, fn_sum },
    { L"TRIM", 1, 1, fn_trim },
    { L"UPPER", 1, 1, fn_upper },
};

#define FUNCTION_COUNT ((int)(sizeof(functions) / sizeof(functions[0])))

/* Parser ------------------------------------------------------------------ */

typedef struct PARSER
{
    const wchar_t *s;
    TOKEN t;
    int error;
    int errpos;
    int depth;
} PARSER;

static void
node_free(NODE *n)
{
    int i;
    if (!n)
        return;
    node_free(n->a);
    node_free(n->b);
    for (i = 0; i < n->nargs; i++)
        node_free(n->args[i]);
    free(n->args);
    free(n->str);
    free(n);
}

static void
advance(PARSER *p)
{
    lex(p->s, p->t.pos + p->t.len, &p->t);
}

static void
fail(PARSER *p)
{
    if (!p->error)
    {
        p->error = 1;
        p->errpos = p->t.pos;
    }
}

static NODE *
new_node(PARSER *p, int kind)
{
    NODE *n = calloc(1, sizeof(*n));
    if (!n)
        fail(p);
    else
        n->kind = kind;
    return n;
}

static NODE *parse_compare(PARSER *p);

static NODE *
binary(PARSER *p, int op, NODE *a, NODE *b)
{
    NODE *n;
    if (!a || !b)
    {
        node_free(a);
        node_free(b);
        return NULL;
    }
    n = new_node(p, N_BIN);
    if (!n)
    {
        node_free(a);
        node_free(b);
        return NULL;
    }
    n->op = op;
    n->a = a;
    n->b = b;
    return n;
}

static NODE *
unary(PARSER *p, int op, NODE *a)
{
    NODE *n;
    if (!a)
        return NULL;
    n = new_node(p, N_UNARY);
    if (!n)
    {
        node_free(a);
        return NULL;
    }
    n->op = op;
    n->a = a;
    return n;
}

static int
find_function(const wchar_t *name, int len)
{
    int i;
    for (i = 0; i < FUNCTION_COUNT; i++)
    {
        if ((int)wcslen(functions[i].name) == len &&
            !text_ncompare(functions[i].name, name, len))
        {
            return i;
        }
    }
    return -1;
}

static NODE *
parse_call(PARSER *p, const wchar_t *name, int len, int namepos)
{
    NODE *n = new_node(p, N_FUNC), **args;
    int count = 0, capacity = 0;

    if (!n)
        return NULL;
    n->func = find_function(name, len);
    advance(p);     /* ( */
    if (p->t.type != T_RP)
    {
        for (;;)
        {
            NODE *arg = parse_compare(p);
            if (!arg)
            {
                node_free(n);
                return NULL;
            }
            if (count == capacity)
            {
                capacity = capacity ? capacity * 2 : 4;
                args = realloc(n->args, capacity * sizeof(NODE *));
                if (!args)
                {
                    node_free(arg);
                    node_free(n);
                    fail(p);
                    return NULL;
                }
                n->args = args;
            }
            n->args[count++] = arg;
            n->nargs = count;
            if (p->t.type != T_SEP)
                break;
            advance(p);
        }
    }
    if (p->t.type != T_RP)
    {
        fail(p);
        node_free(n);
        return NULL;
    }
    advance(p);
    if (n->func >= 0 &&
        (count < functions[n->func].minargs || count > functions[n->func].maxargs))
    {
        /* the wrong number of arguments: at the function's name */
        if (!p->error)
        {
            p->error = 1;
            p->errpos = namepos;
        }
        node_free(n);
        return NULL;
    }
    return n;
}

static NODE *
parse_primary(PARSER *p)
{
    NODE *n = NULL;
    TOKEN t = p->t;

    if (++p->depth > MAX_NESTING)
    {
        fail(p);
        return NULL;
    }

    switch (t.type)
    {
    case T_NUM:
        n = new_node(p, N_NUM);
        if (n)
            n->num = t.num;
        advance(p);
        break;

    case T_STR:
    {
        /* "" in the text is a quote */
        wchar_t *text = malloc((t.len + 1) * sizeof(wchar_t));
        int i, j = 0;
        if (!text)
        {
            fail(p);
            break;
        }
        for (i = t.pos + 1; i < t.pos + t.len - 1; i++)
        {
            text[j++] = p->s[i];
            if (p->s[i] == '"')
                i++;
        }
        text[j] = 0;
        n = new_node(p, N_STR);
        if (n)
            n->str = text;
        else
            free(text);
        advance(p);
        break;
    }

    case T_ERRLIT:
        n = new_node(p, N_ERR);
        if (n)
            n->err = t.err;
        advance(p);
        break;

    case T_REF:
        advance(p);
        if (p->t.type == T_COLON)
        {
            TOKEN t2;
            advance(p);
            t2 = p->t;
            if (t2.type != T_REF)
            {
                fail(p);
                break;
            }
            advance(p);
            if (!t.valid || !t2.valid)
            {
                n = new_node(p, N_ERR);
                if (n)
                    n->err = E_REF;
                break;
            }
            n = new_node(p, N_RANGE);
            if (n)
            {
                n->r1 = t.r < t2.r ? t.r : t2.r;
                n->r2 = t.r < t2.r ? t2.r : t.r;
                n->c1 = t.c < t2.c ? t.c : t2.c;
                n->c2 = t.c < t2.c ? t2.c : t.c;
            }
            break;
        }
        if (!t.valid)
        {
            n = new_node(p, N_ERR);
            if (n)
                n->err = E_REF;
            break;
        }
        n = new_node(p, N_REF);
        if (n)
        {
            n->r1 = n->r2 = t.r;
            n->c1 = n->c2 = t.c;
        }
        break;

    case T_NAME:
        advance(p);
        if (p->t.type == T_LP)
        {
            n = parse_call(p, p->s + t.pos, t.len, t.pos);
            break;
        }
        if (t.len == 4 && !text_ncompare(p->s + t.pos, L"TRUE", 4))
        {
            n = new_node(p, N_BOOL);
            if (n)
                n->num = 1;
        }
        else if (t.len == 5 && !text_ncompare(p->s + t.pos, L"FALSE", 5))
        {
            n = new_node(p, N_BOOL);
        }
        else
        {
            n = new_node(p, N_ERR);
            if (n)
                n->err = E_NAME;
        }
        break;

    case T_LP:
        advance(p);
        n = parse_compare(p);
        if (!n)
            break;
        if (p->t.type != T_RP)
        {
            fail(p);
            node_free(n);
            n = NULL;
            break;
        }
        advance(p);
        break;

    default:
        fail(p);
        break;
    }

    p->depth--;
    return n;
}

static NODE *
parse_postfix(PARSER *p)
{
    NODE *a = parse_primary(p);
    while (a && p->t.type == T_OP && p->t.op == '%')
    {
        advance(p);
        a = unary(p, '%', a);
    }
    return a;
}

static NODE *
parse_unary(PARSER *p)
{
    if (p->t.type == T_OP && (p->t.op == '-' || p->t.op == '+'))
    {
        int op = p->t.op;
        NODE *n;
        if (++p->depth > MAX_NESTING)
        {
            fail(p);
            return NULL;
        }
        advance(p);
        n = unary(p, op, parse_unary(p));
        p->depth--;
        return n;
    }
    return parse_postfix(p);
}

static NODE *
parse_power(PARSER *p)
{
    NODE *a = parse_unary(p);
    while (a && p->t.type == T_OP && p->t.op == '^')
    {
        advance(p);
        a = binary(p, '^', a, parse_unary(p));
    }
    return a;
}

static NODE *
parse_term(PARSER *p)
{
    NODE *a = parse_power(p);
    while (a && p->t.type == T_OP && (p->t.op == '*' || p->t.op == '/'))
    {
        int op = p->t.op;
        advance(p);
        a = binary(p, op, a, parse_power(p));
    }
    return a;
}

static NODE *
parse_additive(PARSER *p)
{
    NODE *a = parse_term(p);
    while (a && p->t.type == T_OP && (p->t.op == '+' || p->t.op == '-'))
    {
        int op = p->t.op;
        advance(p);
        a = binary(p, op, a, parse_term(p));
    }
    return a;
}

static NODE *
parse_concat(PARSER *p)
{
    NODE *a = parse_additive(p);
    while (a && p->t.type == T_OP && p->t.op == '&')
    {
        advance(p);
        a = binary(p, '&', a, parse_additive(p));
    }
    return a;
}

static int
is_comparison(int op)
{
    return op == '=' || op == '<' || op == '>' || op == OP_NE || op == OP_LE || op == OP_GE;
}

static NODE *
parse_compare(PARSER *p)
{
    NODE *a = parse_concat(p);
    while (a && p->t.type == T_OP && is_comparison(p->t.op))
    {
        int op = p->t.op;
        advance(p);
        a = binary(p, op, a, parse_concat(p));
    }
    return a;
}

/* The formula after its =; NULL and *errpos (from the =) on an error */
static NODE *
parse_formula(const wchar_t *text, int *errpos)
{
    PARSER p;
    NODE *n;

    memset(&p, 0, sizeof(p));
    p.s = text;
    lex(text, 0, &p.t);
    n = parse_compare(&p);
    if (n && !p.error && p.t.type != T_END)
        fail(&p);
    if (p.error)
    {
        node_free(n);
        *errpos = p.errpos + 1;
        return NULL;
    }
    return n;
}

/* 0, or the position (from 1, the =) where the formula stops parsing */
int
sheet_formula_error(const wchar_t *input)
{
    int errpos = 0;
    NODE *n;
    if (input[0] != '=' || !input[1])
        return 0;
    n = parse_formula(input + 1, &errpos);
    if (!n)
        return errpos ? errpos : 1;
    node_free(n);
    return 0;
}

static int
node_known(const NODE *n)
{
    int i;
    if (!n)
        return 1;
    if ((n->kind == N_FUNC && n->func < 0) ||
        (n->kind == N_ERR && (n->err == E_NAME || n->err == E_REF)))
    {
        return 0;
    }
    for (i = 0; i < n->nargs; i++)
    {
        if (!node_known(n->args[i]))
            return 0;
    }
    return node_known(n->a) && node_known(n->b);
}

/* 1 for a formula that parses and names only functions, cells and values
   calc.c has: not an unknown function or name, nor a cell past the sheet */
int
sheet_formula_known(const wchar_t *input)
{
    int errpos = 0, known;
    NODE *n;
    if (input[0] != '=' || !input[1])
        return 0;
    n = parse_formula(input + 1, &errpos);
    if (!n)
        return 0;
    known = node_known(n);
    node_free(n);
    return known;
}

/* Cells ------------------------------------------------------------------- */

void
sheet_init(SHEET *s)
{
    memset(s, 0, sizeof(*s));
    s->gen = 1;
}

static void
cell_free(CELL *cell)
{
    if (!cell)
        return;
    free(cell->input);
    node_free(cell->expr);
    val_free(&cell->value);
    free(cell);
}

void
sheet_clear(SHEET *s)
{
    int r, c;
    for (r = 0; r < SHEET_ROWS; r++)
    {
        if (!s->rows[r])
            continue;
        for (c = 0; c < SHEET_COLS; c++)
            cell_free(s->rows[r][c]);
        free(s->rows[r]);
    }
    sheet_init(s);
}

CELL *
sheet_get(const SHEET *s, int r, int c)
{
    if (r < 0 || r >= SHEET_ROWS || c < 0 || c >= SHEET_COLS || !s->rows[r])
        return NULL;
    return s->rows[r][c];
}

static CELL *
cell_make(SHEET *s, int r, int c)
{
    if (r < 0 || r >= SHEET_ROWS || c < 0 || c >= SHEET_COLS)
        return NULL;
    if (!s->rows[r])
    {
        s->rows[r] = calloc(SHEET_COLS, sizeof(CELL *));
        if (!s->rows[r])
            return NULL;
    }
    if (!s->rows[r][c])
    {
        CELL *cell = calloc(1, sizeof(CELL));
        if (!cell)
            return NULL;
        cell->format.decimals = DECIMALS_GENERAL;
        s->rows[r][c] = cell;
    }
    return s->rows[r][c];
}

int
sheet_format_is_default(const FORMAT *f)
{
    return !f->bold && !f->italic && f->align == ALIGN_GENERAL && !f->percent &&
           f->decimals == DECIMALS_GENERAL;
}

/* A cell with neither content nor format goes away */
static void
cell_tidy(SHEET *s, int r, int c)
{
    CELL *cell = sheet_get(s, r, c);
    if (cell && !cell->input && sheet_format_is_default(&cell->format))
    {
        cell_free(cell);
        s->rows[r][c] = NULL;
    }
}

static void
cell_set_content(CELL *cell, const wchar_t *text)
{
    double x;
    int percent, errpos;
    /* copied first: text may be the cell's own input */
    wchar_t *copy = text && text[0] ? sheet_strdup(text) : NULL;

    free(cell->input);
    node_free(cell->expr);
    val_free(&cell->value);
    cell->input = NULL;
    cell->expr = NULL;
    cell->formula = 0;
    cell->gen = 0;

    if (!copy)
        return;
    cell->input = copy;
    text = copy;

    if (text[0] == '=' && text[1])
    {
        cell->formula = 1;
        cell->expr = parse_formula(text + 1, &errpos);
        if (!cell->expr)
            val_err(&cell->value, E_ERROR);
    }
    else if (text[0] == '\'')
    {
        val_str(&cell->value, text + 1);
    }
    else if (sheet_parse_number(text, &x, &percent))
    {
        val_num(&cell->value, x);
        if (percent)
            cell->format.percent = 1;
    }
    else if (!text_compare(text, L"TRUE"))
    {
        val_bool(&cell->value, 1);
    }
    else if (!text_compare(text, L"FALSE"))
    {
        val_bool(&cell->value, 0);
    }
    else
    {
        val_str(&cell->value, text);
    }
}

/* What is typed in a cell: a formula (=...), a number (12.5, 1E3, 50%),
   TRUE or FALSE, or text ('12 is the text 12); empty clears the content */
void
sheet_set_input(SHEET *s, int r, int c, const wchar_t *text)
{
    CELL *cell;
    if (!text || !text[0])
    {
        sheet_clear_content(s, r, c);
        return;
    }
    cell = cell_make(s, r, c);
    if (cell)
        cell_set_content(cell, text);
}

void
sheet_set_format(SHEET *s, int r, int c, const FORMAT *f)
{
    CELL *cell;
    if (sheet_format_is_default(f) && !sheet_get(s, r, c))
        return;
    cell = cell_make(s, r, c);
    if (!cell)
        return;
    cell->format = *f;
    cell_tidy(s, r, c);
}

void
sheet_clear_content(SHEET *s, int r, int c)
{
    CELL *cell = sheet_get(s, r, c);
    if (!cell)
        return;
    cell_set_content(cell, NULL);
    cell_tidy(s, r, c);
}

void
sheet_clear_cell(SHEET *s, int r, int c)
{
    CELL *cell = sheet_get(s, r, c);
    if (!cell)
        return;
    cell_free(cell);
    s->rows[r][c] = NULL;
}

void
sheet_extent(const SHEET *s, int *rows, int *cols)
{
    int r, c;
    *rows = *cols = 0;
    for (r = 0; r < SHEET_ROWS; r++)
    {
        if (!s->rows[r])
            continue;
        for (c = 0; c < SHEET_COLS; c++)
        {
            if (s->rows[r][c])
            {
                *rows = r + 1;
                if (c + 1 > *cols)
                    *cols = c + 1;
            }
        }
    }
}

void
sheet_snap(const SHEET *s, int r, int c, CELLSNAP *snap)
{
    CELL *cell = sheet_get(s, r, c);
    memset(snap, 0, sizeof(*snap));
    snap->format.decimals = DECIMALS_GENERAL;
    if (!cell)
        return;
    snap->present = 1;
    snap->input = cell->input ? sheet_strdup(cell->input) : NULL;
    snap->format = cell->format;
}

void
sheet_unsnap(SHEET *s, int r, int c, const CELLSNAP *snap)
{
    CELL *cell;
    if (!snap->present)
    {
        sheet_clear_cell(s, r, c);
        return;
    }
    cell = cell_make(s, r, c);
    if (!cell)
        return;
    cell->format = snap->format;
    cell_set_content(cell, snap->input);
    /* the input of a number with % sets the format: the snap's wins */
    cell->format = snap->format;
    cell_tidy(s, r, c);
}

void
sheet_snap_free(CELLSNAP *snap)
{
    free(snap->input);
    snap->input = NULL;
}

/* Evaluation -------------------------------------------------------------- */

static void eval(SHEET *s, NODE *n, VALUE *out);

/* The value of a cell, its formula calculated if needed: valid until the
   next change of that cell */
static const VALUE *
cell_result(SHEET *s, CELL *cell)
{
    unsigned deferred;
    VALUE v;

    if (!cell->expr || cell->gen == s->gen)
        return &cell->value;
    if (cell->busy)
        return &circular_value;
    if (s->depth >= MAX_DEPTH)
    {
        /* left for the next pass */
        s->deferred++;
        return &circular_value;
    }

    deferred = s->deferred;
    cell->busy = 1;
    s->depth++;
    eval(s, cell->expr, &v);
    s->depth--;
    cell->busy = 0;

    /* a formula that is only a reference to an empty cell shows 0 */
    if (v.type == V_EMPTY)
        val_num(&v, 0);
    val_free(&cell->value);
    cell->value = v;
    if (s->deferred == deferred)
        cell->gen = s->gen;
    return &cell->value;
}

static void
ref_value(SHEET *s, int r, int c, VALUE *out)
{
    CELL *cell = sheet_get(s, r, c);
    if (!cell)
        *out = empty_value;
    else
        val_copy(out, cell_result(s, cell));
}

/* 0, or the error code */
static int
to_number(const VALUE *v, double *x)
{
    int percent;
    switch (v->type)
    {
    case V_EMPTY:
        *x = 0;
        return 0;
    case V_NUM:
    case V_BOOL:
        *x = v->num;
        return 0;
    case V_STR:
        if (sheet_parse_number(v->str, x, &percent))
            return 0;
        return E_VALUE;
    default:
        return v->err;
    }
}

static int
to_bool(const VALUE *v, int *b)
{
    switch (v->type)
    {
    case V_EMPTY:
        *b = 0;
        return 0;
    case V_NUM:
    case V_BOOL:
        *b = v->num != 0;
        return 0;
    case V_STR:
        if (!text_compare(v->str, L"TRUE"))
        {
            *b = 1;
            return 0;
        }
        if (!text_compare(v->str, L"FALSE"))
        {
            *b = 0;
            return 0;
        }
        return E_VALUE;
    default:
        return v->err;
    }
}

/* The text of a value (allocated), or NULL and the error code */
static wchar_t *
to_text(const VALUE *v, int *err)
{
    wchar_t buf[64];
    *err = 0;
    switch (v->type)
    {
    case V_EMPTY:
        return sheet_strdup(L"");
    case V_STR:
        return sheet_strdup(v->str);
    case V_ERR:
        *err = v->err;
        return NULL;
    default:
        sheet_value_text(v, NULL, 15, buf, 64);
        return sheet_strdup(buf);
    }
}

static int
type_rank(const VALUE *v)
{
    return v->type == V_NUM ? 0 : v->type == V_STR ? 1 : 2;
}

/* Numbers before texts before booleans; an empty value is 0, "" or
   FALSE, as the other one */
static int
compare_values(const VALUE *a, const VALUE *b)
{
    VALUE x = *a, y = *b;
    int rx, ry;

    if (x.type == V_EMPTY && y.type == V_EMPTY)
        return 0;
    if (x.type == V_EMPTY)
    {
        x.type = y.type;
        x.num = 0;
        x.str = (wchar_t *)L"";
    }
    if (y.type == V_EMPTY)
    {
        y.type = x.type;
        y.num = 0;
        y.str = (wchar_t *)L"";
    }
    rx = type_rank(&x);
    ry = type_rank(&y);
    if (rx != ry)
        return rx < ry ? -1 : 1;
    if (x.type == V_STR)
        return text_compare(x.str, y.str);
    return x.num < y.num ? -1 : x.num > y.num ? 1 : 0;
}

static void
eval_unary(SHEET *s, NODE *n, VALUE *out)
{
    VALUE a;
    double x;
    int err;

    eval(s, n->a, &a);
    if (n->op == '+')
    {
        *out = a;
        return;
    }
    err = to_number(&a, &x);
    val_free(&a);
    if (err)
    {
        val_err(out, err);
        return;
    }
    val_num(out, n->op == '-' ? -x : x / 100);
}

static void
eval_binary(SHEET *s, NODE *n, VALUE *out)
{
    VALUE a, b;
    double x, y, r = 0;
    int err;

    eval(s, n->a, &a);
    eval(s, n->b, &b);

    if (n->op == '&')
    {
        wchar_t *ta = to_text(&a, &err), *tb;
        if (err)
        {
            val_err(out, err);
            goto done;
        }
        tb = to_text(&b, &err);
        if (err || !ta || !tb)
        {
            free(ta);
            free(tb);
            val_err(out, err ? err : E_VALUE);
            goto done;
        }
        {
            size_t la = wcslen(ta), lb = wcslen(tb);
            wchar_t *t = malloc((la + lb + 1) * sizeof(wchar_t));
            if (t)
            {
                memcpy(t, ta, la * sizeof(wchar_t));
                memcpy(t + la, tb, (lb + 1) * sizeof(wchar_t));
            }
            free(ta);
            free(tb);
            val_str_take(out, t);
        }
        goto done;
    }

    if (is_comparison(n->op))
    {
        int c;
        if (a.type == V_ERR)
        {
            val_err(out, a.err);
            goto done;
        }
        if (b.type == V_ERR)
        {
            val_err(out, b.err);
            goto done;
        }
        c = compare_values(&a, &b);
        switch (n->op)
        {
        case '=': val_bool(out, c == 0); break;
        case OP_NE: val_bool(out, c != 0); break;
        case '<': val_bool(out, c < 0); break;
        case '>': val_bool(out, c > 0); break;
        case OP_LE: val_bool(out, c <= 0); break;
        default: val_bool(out, c >= 0); break;
        }
        goto done;
    }

    err = to_number(&a, &x);
    if (!err)
        err = to_number(&b, &y);
    if (err)
    {
        val_err(out, err);
        goto done;
    }
    switch (n->op)
    {
    case '+': r = x + y; break;
    case '-': r = x - y; break;
    case '*': r = x * y; break;
    case '/':
        if (y == 0)
        {
            val_err(out, E_DIV0);
            goto done;
        }
        r = x / y;
        break;
    case '^':
        if (x == 0 && y == 0)
        {
            val_err(out, E_NUM);
            goto done;
        }
        if (x == 0 && y < 0)
        {
            val_err(out, E_DIV0);
            goto done;
        }
        r = pow(x, y);
        break;
    }
    if (is_finite(r))
        val_num(out, r);
    else
        val_err(out, E_NUM);

done:
    val_free(&a);
    val_free(&b);
}

static void
eval(SHEET *s, NODE *n, VALUE *out)
{
    switch (n->kind)
    {
    case N_NUM:
        val_num(out, n->num);
        break;
    case N_STR:
        val_str(out, n->str);
        break;
    case N_BOOL:
        val_bool(out, n->num != 0);
        break;
    case N_ERR:
        val_err(out, n->err);
        break;
    case N_REF:
        ref_value(s, n->r1, n->c1, out);
        break;
    case N_RANGE:
        if (n->r1 == n->r2 && n->c1 == n->c2)
            ref_value(s, n->r1, n->c1, out);
        else
            val_err(out, E_VALUE);
        break;
    case N_UNARY:
        eval_unary(s, n, out);
        break;
    case N_BIN:
        eval_binary(s, n, out);
        break;
    case N_FUNC:
        if (n->func < 0)
            val_err(out, E_NAME);
        else
            functions[n->func].impl(s, n->args, n->nargs, out);
        break;
    default:
        val_err(out, E_VALUE);
        break;
    }
}

void
sheet_recalc(SHEET *s)
{
    int pass, r, c, i;

    s->gen++;
    if (!s->gen)
        s->gen = 1;
    for (pass = 0; pass < MAX_PASSES; pass++)
    {
        s->deferred = 0;
        /* alternately down and up the sheet: a long chain of references
           in either direction is done in two passes */
        for (i = 0; i < SHEET_ROWS; i++)
        {
            r = (pass & 1) ? SHEET_ROWS - 1 - i : i;
            if (!s->rows[r])
                continue;
            for (c = 0; c < SHEET_COLS; c++)
            {
                CELL *cell = s->rows[r][c];
                if (cell && cell->expr)
                {
                    s->depth = 0;
                    cell_result(s, cell);
                }
            }
        }
        if (!s->deferred)
            break;
    }
}

/* Function implementations ------------------------------------------------ */

enum { AGG_MATH, AGG_COUNT };

typedef struct AGG
{
    double sum, min, max;
    int count, counta, err;
} AGG;

static void
agg_add(AGG *g, double x)
{
    if (!g->count)
        g->min = g->max = x;
    if (x < g->min)
        g->min = x;
    if (x > g->max)
        g->max = x;
    g->sum += x;
    g->count++;
}

static void
agg_value(AGG *g, const VALUE *v, int fromrange, int mode)
{
    double x;
    int percent;

    if (g->err)
        return;
    switch (v->type)
    {
    case V_NUM:
        g->counta++;
        agg_add(g, v->num);
        break;
    case V_BOOL:
        g->counta++;
        if (!fromrange)
            agg_add(g, v->num);
        break;
    case V_STR:
        g->counta++;
        if (fromrange)
            break;
        if (sheet_parse_number(v->str, &x, &percent))
            agg_add(g, x);
        else if (mode == AGG_MATH)
            g->err = E_VALUE;
        break;
    case V_ERR:
        g->counta++;
        if (mode == AGG_MATH)
            g->err = v->err;
        break;
    }
}

static void
agg_args(SHEET *s, NODE **args, int n, AGG *g, int mode)
{
    int i, r, c;

    memset(g, 0, sizeof(*g));
    for (i = 0; i < n && !g->err; i++)
    {
        NODE *arg = args[i];
        if (arg->kind == N_RANGE || arg->kind == N_REF)
        {
            for (r = arg->r1; r <= arg->r2 && !g->err; r++)
            {
                if (!s->rows[r])
                    continue;
                for (c = arg->c1; c <= arg->c2; c++)
                {
                    CELL *cell = s->rows[r][c];
                    if (cell)
                        agg_value(g, cell_result(s, cell), 1, mode);
                }
            }
        }
        else
        {
            VALUE v;
            eval(s, arg, &v);
            agg_value(g, &v, 0, mode);
            val_free(&v);
        }
    }
}

static void
fn_sum(SHEET *s, NODE **args, int n, VALUE *out)
{
    AGG g;
    agg_args(s, args, n, &g, AGG_MATH);
    if (g.err)
        val_err(out, g.err);
    else
        val_num(out, g.sum);
}

static void
fn_average(SHEET *s, NODE **args, int n, VALUE *out)
{
    AGG g;
    agg_args(s, args, n, &g, AGG_MATH);
    if (g.err)
        val_err(out, g.err);
    else if (!g.count)
        val_err(out, E_DIV0);
    else
        val_num(out, g.sum / g.count);
}

static void
fn_min(SHEET *s, NODE **args, int n, VALUE *out)
{
    AGG g;
    agg_args(s, args, n, &g, AGG_MATH);
    if (g.err)
        val_err(out, g.err);
    else
        val_num(out, g.count ? g.min : 0);
}

static void
fn_max(SHEET *s, NODE **args, int n, VALUE *out)
{
    AGG g;
    agg_args(s, args, n, &g, AGG_MATH);
    if (g.err)
        val_err(out, g.err);
    else
        val_num(out, g.count ? g.max : 0);
}

static void
fn_count(SHEET *s, NODE **args, int n, VALUE *out)
{
    AGG g;
    agg_args(s, args, n, &g, AGG_COUNT);
    val_num(out, g.count);
}

static void
fn_counta(SHEET *s, NODE **args, int n, VALUE *out)
{
    AGG g;
    agg_args(s, args, n, &g, AGG_COUNT);
    val_num(out, g.counta);
}

/* The number of an argument: 1, or 0 with the error in out */
static int
arg_number(SHEET *s, NODE *arg, double *x, VALUE *out)
{
    VALUE v;
    int err;
    eval(s, arg, &v);
    err = to_number(&v, x);
    val_free(&v);
    if (err)
    {
        val_err(out, err);
        return 0;
    }
    return 1;
}

static int
arg_bool(SHEET *s, NODE *arg, int *b, VALUE *out)
{
    VALUE v;
    int err;
    eval(s, arg, &v);
    err = to_bool(&v, b);
    val_free(&v);
    if (err)
    {
        val_err(out, err);
        return 0;
    }
    return 1;
}

/* The text of an argument (allocated), or NULL with the error in out */
static wchar_t *
arg_text(SHEET *s, NODE *arg, VALUE *out)
{
    VALUE v;
    int err;
    wchar_t *text;
    eval(s, arg, &v);
    text = to_text(&v, &err);
    val_free(&v);
    if (!text)
        val_err(out, err ? err : E_VALUE);
    return text;
}

static void
number_result(VALUE *out, double x)
{
    if (is_finite(x))
        val_num(out, x);
    else
        val_err(out, E_NUM);
}

static void
fn_abs(SHEET *s, NODE **args, int n, VALUE *out)
{
    double x;
    if (arg_number(s, args[0], &x, out))
        val_num(out, fabs(x));
}

static void
fn_int(SHEET *s, NODE **args, int n, VALUE *out)
{
    double x;
    if (arg_number(s, args[0], &x, out))
        val_num(out, floor(x));
}

static void
fn_sqrt(SHEET *s, NODE **args, int n, VALUE *out)
{
    double x;
    if (!arg_number(s, args[0], &x, out))
        return;
    if (x < 0)
        val_err(out, E_NUM);
    else
        val_num(out, sqrt(x));
}

static void
fn_round(SHEET *s, NODE **args, int n, VALUE *out)
{
    double x, digits = 0, scale, y;
    if (!arg_number(s, args[0], &x, out))
        return;
    if (n > 1 && !arg_number(s, args[1], &digits, out))
        return;
    digits = digits < 0 ? ceil(digits) : floor(digits);
    if (digits > 15)
        digits = 15;
    if (digits < -15)
        digits = -15;
    scale = pow(10, digits);
    y = round15(fabs(x) * scale);
    y = floor(y + 0.5) / scale;
    number_result(out, x < 0 ? -y : y);
}

static void
fn_mod(SHEET *s, NODE **args, int n, VALUE *out)
{
    double x, y;
    if (!arg_number(s, args[0], &x, out) || !arg_number(s, args[1], &y, out))
        return;
    if (y == 0)
        val_err(out, E_DIV0);
    else
        number_result(out, x - y * floor(x / y));
}

static void
fn_power(SHEET *s, NODE **args, int n, VALUE *out)
{
    double x, y;
    if (!arg_number(s, args[0], &x, out) || !arg_number(s, args[1], &y, out))
        return;
    if (x == 0 && y == 0)
        val_err(out, E_NUM);
    else if (x == 0 && y < 0)
        val_err(out, E_DIV0);
    else
        number_result(out, pow(x, y));
}

static void
fn_pi(SHEET *s, NODE **args, int n, VALUE *out)
{
    val_num(out, 3.14159265358979323846);
}

static void
fn_if(SHEET *s, NODE **args, int n, VALUE *out)
{
    int b;
    if (!arg_bool(s, args[0], &b, out))
        return;
    if (b)
        eval(s, args[1], out);
    else if (n > 2)
        eval(s, args[2], out);
    else
        val_bool(out, 0);
    if (out->type == V_EMPTY)
        val_num(out, 0);
}

/* AND and OR: booleans and numbers; texts and empty cells of ranges are
   left out */
static void
logical(SHEET *s, NODE **args, int n, VALUE *out, int isand)
{
    int i, r, c, seen = 0, result = isand, b;

    for (i = 0; i < n; i++)
    {
        NODE *arg = args[i];
        if (arg->kind == N_RANGE || arg->kind == N_REF)
        {
            for (r = arg->r1; r <= arg->r2; r++)
            {
                if (!s->rows[r])
                    continue;
                for (c = arg->c1; c <= arg->c2; c++)
                {
                    CELL *cell = s->rows[r][c];
                    const VALUE *v;
                    if (!cell)
                        continue;
                    v = cell_result(s, cell);
                    if (v->type == V_ERR)
                    {
                        val_err(out, v->err);
                        return;
                    }
                    if (v->type == V_NUM || v->type == V_BOOL)
                    {
                        seen = 1;
                        b = v->num != 0;
                        result = isand ? result && b : result || b;
                    }
                }
            }
        }
        else
        {
            if (!arg_bool(s, arg, &b, out))
                return;
            seen = 1;
            result = isand ? result && b : result || b;
        }
    }
    if (!seen)
        val_err(out, E_VALUE);
    else
        val_bool(out, result);
}

static void
fn_and(SHEET *s, NODE **args, int n, VALUE *out)
{
    logical(s, args, n, out, 1);
}

static void
fn_or(SHEET *s, NODE **args, int n, VALUE *out)
{
    logical(s, args, n, out, 0);
}

static void
fn_not(SHEET *s, NODE **args, int n, VALUE *out)
{
    int b;
    if (arg_bool(s, args[0], &b, out))
        val_bool(out, !b);
}

static void
fn_len(SHEET *s, NODE **args, int n, VALUE *out)
{
    wchar_t *text = arg_text(s, args[0], out);
    if (!text)
        return;
    val_num(out, (double)wcslen(text));
    free(text);
}

static void
fn_upper(SHEET *s, NODE **args, int n, VALUE *out)
{
    wchar_t *text = arg_text(s, args[0], out), *p;
    if (!text)
        return;
    for (p = text; *p; p++)
        *p = (wchar_t)towupper(*p);
    val_str_take(out, text);
}

static void
fn_lower(SHEET *s, NODE **args, int n, VALUE *out)
{
    wchar_t *text = arg_text(s, args[0], out), *p;
    if (!text)
        return;
    for (p = text; *p; p++)
        *p = (wchar_t)towlower(*p);
    val_str_take(out, text);
}

/* The part of text from start (from 0), count characters */
static void
substring(VALUE *out, wchar_t *text, double start, double count)
{
    size_t len = wcslen(text), from, n;
    if (start < 0 || count < 0)
    {
        free(text);
        val_err(out, E_VALUE);
        return;
    }
    from = start > (double)len ? len : (size_t)start;
    n = count > (double)(len - from) ? len - from : (size_t)count;
    memmove(text, text + from, n * sizeof(wchar_t));
    text[n] = 0;
    val_str_take(out, text);
}

static void
fn_left(SHEET *s, NODE **args, int n, VALUE *out)
{
    double count = 1;
    wchar_t *text;
    if (n > 1 && !arg_number(s, args[1], &count, out))
        return;
    text = arg_text(s, args[0], out);
    if (text)
        substring(out, text, 0, floor(count));
}

static void
fn_right(SHEET *s, NODE **args, int n, VALUE *out)
{
    double count = 1, len;
    wchar_t *text;
    if (n > 1 && !arg_number(s, args[1], &count, out))
        return;
    text = arg_text(s, args[0], out);
    if (!text)
        return;
    count = floor(count);
    len = (double)wcslen(text);
    if (count < 0)
    {
        free(text);
        val_err(out, E_VALUE);
        return;
    }
    substring(out, text, count > len ? 0 : len - count, count);
}

static void
fn_mid(SHEET *s, NODE **args, int n, VALUE *out)
{
    double start, count;
    wchar_t *text;
    if (!arg_number(s, args[1], &start, out) || !arg_number(s, args[2], &count, out))
        return;
    start = floor(start);
    if (start < 1)
    {
        val_err(out, E_VALUE);
        return;
    }
    text = arg_text(s, args[0], out);
    if (text)
        substring(out, text, start - 1, floor(count));
}

static void
fn_trim(SHEET *s, NODE **args, int n, VALUE *out)
{
    wchar_t *text = arg_text(s, args[0], out), *src, *dst;
    if (!text)
        return;
    /* no blanks at the ends, one between words */
    for (src = dst = text; *src; src++)
    {
        if (*src == ' ' && (dst == text || dst[-1] == ' '))
            continue;
        *dst++ = *src;
    }
    if (dst > text && dst[-1] == ' ')
        dst--;
    *dst = 0;
    val_str_take(out, text);
}

static void
fn_concatenate(SHEET *s, NODE **args, int n, VALUE *out)
{
    wchar_t *result = sheet_strdup(L""), *text, *grown;
    size_t len = 0, add;
    int i;

    for (i = 0; i < n && result; i++)
    {
        text = arg_text(s, args[i], out);
        if (!text)
        {
            free(result);
            return;
        }
        add = wcslen(text);
        grown = realloc(result, (len + add + 1) * sizeof(wchar_t));
        if (!grown)
        {
            free(text);
            free(result);
            val_err(out, E_VALUE);
            return;
        }
        result = grown;
        memcpy(result + len, text, (add + 1) * sizeof(wchar_t));
        len += add;
        free(text);
    }
    val_str_take(out, result);
}

/* Rewriting references ---------------------------------------------------- */

typedef struct BUFFER
{
    wchar_t *text;
    size_t len, size;
    int failed;
} BUFFER;

static void
buf_add(BUFFER *b, const wchar_t *text, size_t len)
{
    if (b->failed)
        return;
    if (b->len + len + 1 > b->size)
    {
        size_t size = (b->len + len + 1) * 2;
        wchar_t *grown = realloc(b->text, size * sizeof(wchar_t));
        if (!grown)
        {
            b->failed = 1;
            return;
        }
        b->text = grown;
        b->size = size;
    }
    memcpy(b->text + b->len, text, len * sizeof(wchar_t));
    b->len += len;
    b->text[b->len] = 0;
}

static void
buf_ref(BUFFER *b, const TOKEN *t)
{
    wchar_t text[24], col[4];
    int n = 0, row = t->r + 1, i, digits[8], nd = 0;

    if (t->absc)
        text[n++] = '$';
    sheet_col_name(t->c, col);
    for (i = 0; col[i]; i++)
        text[n++] = col[i];
    if (t->absr)
        text[n++] = '$';
    do
    {
        digits[nd++] = row % 10;
        row /= 10;
    } while (row && nd < 8);
    while (nd)
        text[n++] = (wchar_t)('0' + digits[--nd]);
    buf_add(b, text, n);
}

typedef int (*REFMAP)(void *ctx, TOKEN *a, TOKEN *b);

/* The formula with its references mapped; a reference that goes away is
   #REF! */
static wchar_t *
rewrite(const wchar_t *in, REFMAP map, void *ctx)
{
    BUFFER b;
    TOKEN t, colon, t2;
    int pos = 1, range;

    memset(&b, 0, sizeof(b));
    if (in[0] != '=')
        return sheet_strdup(in);
    buf_add(&b, L"=", 1);
    for (;;)
    {
        lex(in, pos, &t);
        buf_add(&b, in + pos, t.pos - pos);
        if (t.type == T_END)
            break;
        if (t.type == T_BAD)
        {
            buf_add(&b, in + t.pos, wcslen(in + t.pos));
            break;
        }
        if (t.type != T_REF)
        {
            buf_add(&b, in + t.pos, t.len);
            pos = t.pos + t.len;
            continue;
        }

        range = 0;
        lex(in, t.pos + t.len, &colon);
        if (colon.type == T_COLON)
        {
            lex(in, colon.pos + colon.len, &t2);
            range = t2.type == T_REF;
        }
        pos = range ? t2.pos + t2.len : t.pos + t.len;
        if (!t.valid || (range && !t2.valid))
        {
            buf_add(&b, in + t.pos, pos - t.pos);
            continue;
        }
        if (!map(ctx, &t, range ? &t2 : NULL))
        {
            buf_add(&b, L"#REF!", 5);
            continue;
        }
        buf_ref(&b, &t);
        if (range)
        {
            buf_add(&b, in + t.pos + t.len, t2.pos - (t.pos + t.len));
            buf_ref(&b, &t2);
        }
    }
    if (b.failed)
    {
        free(b.text);
        return NULL;
    }
    return b.text;
}

typedef struct SHIFT
{
    int dr, dc;
} SHIFT;

static int
shift_one(TOKEN *t, const SHIFT *sh)
{
    if (!t->absr)
        t->r += sh->dr;
    if (!t->absc)
        t->c += sh->dc;
    return t->r >= 0 && t->r < SHEET_ROWS && t->c >= 0 && t->c < SHEET_COLS;
}

static int
map_shift(void *ctx, TOKEN *a, TOKEN *b)
{
    return shift_one(a, ctx) && (!b || shift_one(b, ctx));
}

/* The formula as copied dr rows down and dc columns right: its relative
   references move with it */
wchar_t *
sheet_shift_formula(const wchar_t *input, int dr, int dc)
{
    SHIFT sh;
    sh.dr = dr;
    sh.dc = dc;
    return rewrite(input, map_shift, &sh);
}

typedef struct STRUCTURE
{
    int isrow, at, count;   /* count > 0 inserted, < 0 deleted */
} STRUCTURE;

static int
map_structure(void *ctx, TOKEN *a, TOKEN *b)
{
    const STRUCTURE *st = ctx;
    int limit = st->isrow ? SHEET_ROWS : SHEET_COLS;
    int *pa = st->isrow ? &a->r : &a->c;
    int at = st->at, n = st->count < 0 ? -st->count : st->count;

    if (!b)
    {
        if (st->count > 0)
        {
            if (*pa >= at)
                *pa += n;
            return *pa < limit;
        }
        if (*pa >= at && *pa < at + n)
            return 0;
        if (*pa >= at + n)
            *pa -= n;
        return 1;
    }
    else
    {
        int *pb = st->isrow ? &b->r : &b->c;
        int lo = *pa < *pb ? *pa : *pb, hi = *pa < *pb ? *pb : *pa;
        if (st->count > 0)
        {
            if (lo >= at)
                lo += n;
            if (hi >= at)
                hi += n;
            if (lo >= limit)
                return 0;
            if (hi >= limit)
                hi = limit - 1;
        }
        else
        {
            if (lo >= at + n)
                lo -= n;
            else if (lo >= at)
                lo = at;
            if (hi >= at + n)
                hi -= n;
            else if (hi >= at)
                hi = at - 1;
            if (lo > hi)
                return 0;
        }
        *pa = lo;
        *pb = hi;
        return 1;
    }
}

static void
adjust_formulas(SHEET *s, int isrow, int at, int count)
{
    STRUCTURE st;
    int r, c;

    st.isrow = isrow;
    st.at = at;
    st.count = count;
    for (r = 0; r < SHEET_ROWS; r++)
    {
        if (!s->rows[r])
            continue;
        for (c = 0; c < SHEET_COLS; c++)
        {
            CELL *cell = s->rows[r][c];
            wchar_t *input;
            FORMAT format;
            if (!cell || !cell->formula)
                continue;
            input = rewrite(cell->input, map_structure, &st);
            if (!input)
                continue;
            format = cell->format;
            cell_set_content(cell, input);
            cell->format = format;
            free(input);
        }
    }
}

/* count rows (or columns) inserted before at: the last ones of the sheet
   are lost */
void
sheet_insert(SHEET *s, int isrow, int at, int count)
{
    int limit = isrow ? SHEET_ROWS : SHEET_COLS, r, c;

    if (at < 0 || at >= limit || count <= 0)
        return;
    if (count > limit - at)
        count = limit - at;

    if (isrow)
    {
        for (r = SHEET_ROWS - count; r < SHEET_ROWS; r++)
        {
            if (!s->rows[r])
                continue;
            for (c = 0; c < SHEET_COLS; c++)
                cell_free(s->rows[r][c]);
            free(s->rows[r]);
        }
        memmove(&s->rows[at + count], &s->rows[at],
                (SHEET_ROWS - count - at) * sizeof(s->rows[0]));
        memset(&s->rows[at], 0, count * sizeof(s->rows[0]));
    }
    else
    {
        for (r = 0; r < SHEET_ROWS; r++)
        {
            CELL **row = s->rows[r];
            if (!row)
                continue;
            for (c = SHEET_COLS - count; c < SHEET_COLS; c++)
                cell_free(row[c]);
            memmove(&row[at + count], &row[at], (SHEET_COLS - count - at) * sizeof(CELL *));
            memset(&row[at], 0, count * sizeof(CELL *));
        }
        memmove(&s->colwidth[at + count], &s->colwidth[at],
                (SHEET_COLS - count - at) * sizeof(int));
        memset(&s->colwidth[at], 0, count * sizeof(int));
    }
    adjust_formulas(s, isrow, at, count);
}

void
sheet_delete(SHEET *s, int isrow, int at, int count)
{
    int limit = isrow ? SHEET_ROWS : SHEET_COLS, r, c;

    if (at < 0 || at >= limit || count <= 0)
        return;
    if (count > limit - at)
        count = limit - at;

    if (isrow)
    {
        for (r = at; r < at + count; r++)
        {
            if (!s->rows[r])
                continue;
            for (c = 0; c < SHEET_COLS; c++)
                cell_free(s->rows[r][c]);
            free(s->rows[r]);
        }
        memmove(&s->rows[at], &s->rows[at + count],
                (SHEET_ROWS - count - at) * sizeof(s->rows[0]));
        memset(&s->rows[SHEET_ROWS - count], 0, count * sizeof(s->rows[0]));
    }
    else
    {
        for (r = 0; r < SHEET_ROWS; r++)
        {
            CELL **row = s->rows[r];
            if (!row)
                continue;
            for (c = at; c < at + count; c++)
                cell_free(row[c]);
            memmove(&row[at], &row[at + count], (SHEET_COLS - count - at) * sizeof(CELL *));
            memset(&row[SHEET_COLS - count], 0, count * sizeof(CELL *));
        }
        memmove(&s->colwidth[at], &s->colwidth[at + count],
                (SHEET_COLS - count - at) * sizeof(int));
        memset(&s->colwidth[SHEET_COLS - count], 0, count * sizeof(int));
    }
    adjust_formulas(s, isrow, at, -count);
}
