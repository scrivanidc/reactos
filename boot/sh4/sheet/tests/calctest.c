/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Spreadsheet: tests of calc.c and file.c on the build host
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 *   cc -O2 -Wall -I.. -o calctest calctest.c ../calc.c ../file.c -lm
 *   ./calctest
 */

#include <stdlib.h>
#include <string.h>
#include "sheet.h"

static int failures, checks;
static SHEET sheet;

static void
set(const char *ref, const wchar_t *input)
{
    wchar_t name[16];
    int r, c, i;
    for (i = 0; ref[i]; i++)
        name[i] = (wchar_t)ref[i];
    name[i] = 0;
    if (!sheet_parse_ref(name, &r, &c))
    {
        printf("bad reference %s\n", ref);
        exit(1);
    }
    sheet_set_input(&sheet, r, c, input);
}

static void
shown(const char *ref, wchar_t *buf, int size)
{
    wchar_t name[16];
    int r, c, i;
    CELL *cell;
    for (i = 0; ref[i]; i++)
        name[i] = (wchar_t)ref[i];
    name[i] = 0;
    sheet_parse_ref(name, &r, &c);
    cell = sheet_get(&sheet, r, c);
    buf[0] = 0;
    if (cell)
        sheet_value_text(&cell->value, &cell->format, 0, buf, size);
}

static void
expect(const char *ref, const wchar_t *want, int line)
{
    wchar_t buf[256];
    checks++;
    shown(ref, buf, 256);
    if (wcscmp(buf, want))
    {
        failures++;
        printf("line %d: %s is \"%ls\", expected \"%ls\"\n", line, ref, buf, want);
    }
}

#define EXPECT(ref, want) expect(ref, want, __LINE__)

/* A formula alone in A1, its value */
static void
formula(const wchar_t *input, const wchar_t *want, int line)
{
    sheet_clear(&sheet);
    set("B1", L"2");
    set("B2", L"3");
    set("B3", L"hello");
    set("B4", L"4");
    set("A1", input);
    sheet_recalc(&sheet);
    expect("A1", want, line);
}

#define FORMULA(input, want) formula(input, want, __LINE__)

static void
expect_text(const wchar_t *got, const wchar_t *want, int line)
{
    checks++;
    if (!got || wcscmp(got, want))
    {
        failures++;
        printf("line %d: \"%ls\", expected \"%ls\"\n", line, got ? got : L"(null)", want);
    }
}

#define EXPECT_TEXT(got, want) expect_text(got, want, __LINE__)

static void
test_formulas(void)
{
    FORMULA(L"=1+2*3", L"7");
    FORMULA(L"=(1+2)*3", L"9");
    FORMULA(L"=2^3^2", L"64");
    FORMULA(L"=-2^2", L"4");
    FORMULA(L"=10/4", L"2.5");
    FORMULA(L"=1/0", L"#DIV/0!");
    FORMULA(L"=1/3", L"0.3333333333");
    FORMULA(L"=50%", L"0.5");
    FORMULA(L"=B1+B2", L"5");
    FORMULA(L"=b1*$B$2", L"6");
    FORMULA(L"=B1+B3", L"#VALUE!");
    FORMULA(L"=B1+C9", L"2");
    FORMULA(L"=C9", L"0");
    FORMULA(L"=SUM(B1:B4)", L"9");
    FORMULA(L"=sum(B1:B4; 10)", L"19");
    FORMULA(L"=AVERAGE(B1:B4)", L"3");
    FORMULA(L"=AVERAGE(C1:C4)", L"#DIV/0!");
    FORMULA(L"=MIN(B1:B4)", L"2");
    FORMULA(L"=MAX(B1:B4)", L"4");
    FORMULA(L"=COUNT(B1:B4)", L"3");
    FORMULA(L"=COUNTA(B1:B4)", L"4");
    FORMULA(L"=IF(B1>1,\"big\",\"small\")", L"big");
    FORMULA(L"=IF(B1>5,\"big\",\"small\")", L"small");
    FORMULA(L"=IF(B1>5,1)", L"FALSE");
    FORMULA(L"=B3&\" world\"", L"hello world");
    FORMULA(L"=\"a\"\"b\"", L"a\"b");
    FORMULA(L"=B1=2", L"TRUE");
    FORMULA(L"=B1<>2", L"FALSE");
    FORMULA(L"=\"abc\"=\"ABC\"", L"TRUE");
    FORMULA(L"=\"b\">\"a\"", L"TRUE");
    FORMULA(L"=1<\"a\"", L"TRUE");
    FORMULA(L"=AND(TRUE, B1>1)", L"TRUE");
    FORMULA(L"=OR(FALSE, B1>5)", L"FALSE");
    FORMULA(L"=NOT(B1>5)", L"TRUE");
    FORMULA(L"=ROUND(2.675, 2)", L"2.68");
    FORMULA(L"=ROUND(-2.5)", L"-3");
    FORMULA(L"=ROUND(1234, -2)", L"1200");
    FORMULA(L"=INT(-1.5)", L"-2");
    FORMULA(L"=MOD(-7, 3)", L"2");
    FORMULA(L"=MOD(7, 0)", L"#DIV/0!");
    FORMULA(L"=SQRT(16)", L"4");
    FORMULA(L"=SQRT(-1)", L"#NUM!");
    FORMULA(L"=POWER(2, 10)", L"1024");
    FORMULA(L"=PI()", L"3.141592654");
    FORMULA(L"=ABS(-3)", L"3");
    FORMULA(L"=LEN(B3)", L"5");
    FORMULA(L"=UPPER(B3)", L"HELLO");
    FORMULA(L"=LEFT(B3, 2)", L"he");
    FORMULA(L"=RIGHT(B3, 3)", L"llo");
    FORMULA(L"=MID(B3, 2, 3)", L"ell");
    FORMULA(L"=TRIM(\"  a   b  \")", L"a b");
    FORMULA(L"=CONCATENATE(\"x\", B1, \"y\")", L"x2y");
    FORMULA(L"=1E3+1", L"1001");
    FORMULA(L"=10^20", L"1E+20");
    FORMULA(L"=1/3*1E-9", L"3.333333333E-10");
    FORMULA(L"=NOSUCH(1)", L"#NAME?");
    FORMULA(L"=foo", L"#NAME?");
    FORMULA(L"=1+", L"#ERROR!");
    FORMULA(L"=SUM(1,2", L"#ERROR!");
    FORMULA(L"=IF(1)", L"#ERROR!");
    FORMULA(L"=A1+1", L"#CIRC!");
    FORMULA(L"=SUM(A1:A3)", L"#CIRC!");
    FORMULA(L"=#REF!+1", L"#REF!");
    FORMULA(L"=ZZZ1", L"#REF!");
}

static void
test_inputs(void)
{
    sheet_clear(&sheet);
    set("A1", L"12.5");
    set("A2", L"'12");
    set("A3", L"50%");
    set("A4", L"true");
    set("A5", L"  7  ");
    set("A6", L"1,5");
    set("A7", L"=");
    sheet_recalc(&sheet);
    EXPECT("A1", L"12.5");
    EXPECT("A2", L"12");
    EXPECT("A3", L"50%");
    EXPECT("A4", L"TRUE");
    EXPECT("A5", L"7");
    EXPECT("A6", L"1,5");
    EXPECT("A7", L"=");
    checks++;
    if (sheet_get(&sheet, 1, 0)->value.type != V_STR)
    {
        failures++;
        printf("'12 is not text\n");
    }
}

static void
test_chains(void)
{
    wchar_t input[32];
    int r;

    /* A1 = A2 + 1, ..., A999 = A1000 + 1, A1000 = 1: deeper than one pass */
    sheet_clear(&sheet);
    for (r = 0; r < 999; r++)
    {
        swprintf(input, 32, L"=A%d+1", r + 2);
        sheet_set_input(&sheet, r, 0, input);
    }
    sheet_set_input(&sheet, 999, 0, L"1");
    sheet_recalc(&sheet);
    EXPECT("A1", L"1000");
    EXPECT("A500", L"501");

    /* the other way */
    sheet_clear(&sheet);
    sheet_set_input(&sheet, 0, 1, L"1");
    for (r = 1; r < 1000; r++)
    {
        swprintf(input, 32, L"=B%d+1", r);
        sheet_set_input(&sheet, r, 1, input);
    }
    sheet_recalc(&sheet);
    EXPECT("B1000", L"1000");

    /* a cycle of two */
    sheet_clear(&sheet);
    set("A1", L"=B1");
    set("B1", L"=A1");
    set("C1", L"=A1+1");
    sheet_recalc(&sheet);
    EXPECT("A1", L"#CIRC!");
    EXPECT("B1", L"#CIRC!");
    EXPECT("C1", L"#CIRC!");
}

static void
test_formats(void)
{
    FORMAT f;
    sheet_clear(&sheet);
    set("A1", L"3.14159");
    f.bold = 0; f.italic = 0; f.align = 0; f.percent = 0; f.decimals = 2;
    sheet_set_format(&sheet, 0, 0, &f);
    set("A2", L"0.256");
    f.decimals = 1;
    f.percent = 1;
    sheet_set_format(&sheet, 1, 0, &f);
    set("A3", L"-0.001");
    f.decimals = 2;
    f.percent = 0;
    sheet_set_format(&sheet, 2, 0, &f);
    sheet_recalc(&sheet);
    EXPECT("A1", L"3.14");
    EXPECT("A2", L"25.6%");
    EXPECT("A3", L"0.00");
}

static void
test_rewrite(void)
{
    wchar_t *t;

    t = sheet_shift_formula(L"=A1+$B$2+C$3+$D4", 2, 1);
    EXPECT_TEXT(t, L"=B3+$B$2+D$3+$D6");
    free(t);
    t = sheet_shift_formula(L"=SUM(A1:B2) * 2", 1, 0);
    EXPECT_TEXT(t, L"=SUM(A2:B3) * 2");
    free(t);
    t = sheet_shift_formula(L"=A1+\"A1\"", 0, 1);
    EXPECT_TEXT(t, L"=B1+\"A1\"");
    free(t);
    t = sheet_shift_formula(L"=A1", -1, 0);
    EXPECT_TEXT(t, L"=#REF!");
    free(t);
    t = sheet_shift_formula(L"12", 5, 5);
    EXPECT_TEXT(t, L"12");
    free(t);

    /* rows inserted and deleted */
    sheet_clear(&sheet);
    set("A1", L"1");
    set("A2", L"2");
    set("A3", L"3");
    set("B1", L"=SUM(A1:A3)");
    set("B2", L"=A3*10");
    sheet_insert(&sheet, 1, 1, 2);      /* before row 2 */
    sheet_recalc(&sheet);
    EXPECT("B1", L"6");
    EXPECT_TEXT(sheet_get(&sheet, 0, 1)->input, L"=SUM(A1:A5)");
    EXPECT_TEXT(sheet_get(&sheet, 3, 1)->input, L"=A5*10");
    EXPECT("A5", L"3");

    sheet_delete(&sheet, 1, 4, 1);      /* row 5, the 3 */
    sheet_recalc(&sheet);
    EXPECT_TEXT(sheet_get(&sheet, 0, 1)->input, L"=SUM(A1:A4)");
    EXPECT_TEXT(sheet_get(&sheet, 3, 1)->input, L"=#REF!*10");
    EXPECT("B1", L"3");
    EXPECT("B4", L"#REF!");

    /* a column deleted */
    sheet_clear(&sheet);
    set("A1", L"1");
    set("B1", L"2");
    set("C1", L"=A1+B1");
    sheet_delete(&sheet, 0, 0, 1);
    sheet_recalc(&sheet);
    EXPECT_TEXT(sheet_get(&sheet, 0, 1)->input, L"=#REF!+A1");
    EXPECT("B1", L"#REF!");
}

static void
test_files(void)
{
    FILE *f;
    int truncated;
    FORMAT fm;

    sheet_clear(&sheet);
    set("A1", L"Name\twith tab");
    set("B2", L"=SUM(C1:C3)");
    set("C1", L"1.5");
    set("C2", L"Olá, \"mundo\"");
    fm.bold = 1; fm.italic = 0; fm.align = ALIGN_RIGHT; fm.percent = 0; fm.decimals = 2;
    sheet_set_format(&sheet, 0, 2, &fm);
    sheet.colwidth[1] = 120;
    sheet_recalc(&sheet);

    f = tmpfile();
    sheet_save_native(&sheet, f);
    rewind(f);
    sheet_clear(&sheet);
    checks++;
    if (sheet_load_native(&sheet, f))
    {
        failures++;
        printf("native load failed\n");
    }
    fclose(f);
    sheet_recalc(&sheet);
    EXPECT("A1", L"Name\twith tab");
    EXPECT("B2", L"1.5");
    EXPECT("C1", L"1.50");
    EXPECT("C2", L"Olá, \"mundo\"");
    EXPECT_TEXT(sheet_get(&sheet, 1, 1)->input, L"=SUM(C1:C3)");
    checks++;
    if (sheet.colwidth[1] != 120 || !sheet_get(&sheet, 0, 2)->format.bold ||
        sheet_get(&sheet, 0, 2)->format.align != ALIGN_RIGHT)
    {
        failures++;
        printf("native format lost\n");
    }

    f = tmpfile();
    sheet_save_csv(&sheet, f);
    rewind(f);
    sheet_clear(&sheet);
    sheet_load_csv(&sheet, f, &truncated);
    fclose(f);
    sheet_recalc(&sheet);
    EXPECT("B2", L"1.5");
    EXPECT("C1", L"1.5");
    EXPECT("C2", L"Olá, \"mundo\"");

    /* semicolons and decimal commas, Windows-1252 */
    f = tmpfile();
    fputs("a;b;c\r\n1,5;\"2,5\";\xe9t\xe9\r\n", f);
    rewind(f);
    sheet_clear(&sheet);
    sheet_load_csv(&sheet, f, &truncated);
    fclose(f);
    sheet_set_input(&sheet, 2, 0, L"=A2+B2");
    sheet_recalc(&sheet);
    EXPECT("A2", L"1.5");
    EXPECT("C2", L"\u00e9t\u00e9");
    EXPECT("A3", L"4");

    /* not a sheet */
    f = tmpfile();
    fputs("hello\n", f);
    rewind(f);
    checks++;
    if (sheet_load_native(&sheet, f) != -1)
    {
        failures++;
        printf("a text file loaded as a sheet\n");
    }
    fclose(f);
}

int
main(void)
{
    sheet_init(&sheet);
    test_formulas();
    test_inputs();
    test_chains();
    test_formats();
    test_rewrite();
    test_files();
    sheet_clear(&sheet);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
