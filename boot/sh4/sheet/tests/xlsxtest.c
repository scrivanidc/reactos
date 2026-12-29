/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Spreadsheet: tests of xlsx.c on the build host
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * With Z the zlib of the tree (sdk/lib/3rdparty/zlib) and ZI its headers
 * (sdk/include/reactos/libs/zlib):
 *
 *   python3 mkxlsx.py fixture.xlsx
 *   cc -O2 -Wall -I.. -I$ZI -I$Z/contrib/minizip -o xlsxtest xlsxtest.c \
 *      ../xlsx.c ../calc.c ../file.c $Z/adler32.c $Z/crc32.c $Z/deflate.c \
 *      $Z/inflate.c $Z/inffast.c $Z/inftrees.c $Z/trees.c $Z/zutil.c \
 *      $Z/contrib/minizip/ioapi.c $Z/contrib/minizip/zip.c \
 *      $Z/contrib/minizip/unzip.c -lm
 *   ./xlsxtest fixture.xlsx written.xlsx
 *
 * It reads the fixture of mkxlsx.py (as Excel writes a workbook), then
 * writes a sheet as written.xlsx and reads that back.
 */

#include <stdlib.h>
#include <string.h>
#include "sheet.h"

static int failures, checks;

static CELL *
at(SHEET *s, const char *ref)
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
    return sheet_get(s, r, c);
}

static void
check(int ok, int line, const char *what)
{
    checks++;
    if (!ok)
    {
        failures++;
        printf("line %d: %s\n", line, what);
    }
}

#define CHECK(x) check((x), __LINE__, #x)

static void
expect_input(SHEET *s, const char *ref, const wchar_t *want, int line)
{
    CELL *cell = at(s, ref);
    const wchar_t *got = cell && cell->input ? cell->input : L"";
    checks++;
    if (wcscmp(got, want))
    {
        failures++;
        printf("line %d: %s input \"%ls\", expected \"%ls\"\n", line, ref, got, want);
    }
}

static void
expect_shown(SHEET *s, const char *ref, const wchar_t *want, int line)
{
    wchar_t buf[256] = L"";
    CELL *cell = at(s, ref);
    checks++;
    if (cell)
        sheet_value_text(&cell->value, &cell->format, 0, buf, 256);
    if (wcscmp(buf, want))
    {
        failures++;
        printf("line %d: %s shown \"%ls\", expected \"%ls\"\n", line, ref, buf, want);
    }
}

#define INPUT(ref, want) expect_input(s, ref, want, __LINE__)
#define SHOWN(ref, want) expect_shown(s, ref, want, __LINE__)

static FORMAT
fmt(SHEET *s, const char *ref)
{
    CELL *cell = at(s, ref);
    FORMAT f;
    memset(&f, 0, sizeof(f));
    f.decimals = 99;
    return cell ? cell->format : f;
}

static void
fixture(const char *path)
{
    static SHEET sheet;
    SHEET *s = &sheet;
    FILE *f = fopen(path, "rb");
    int notes, kept, result;

    if (!f)
    {
        printf("cannot open %s\n", path);
        exit(1);
    }
    sheet_init(s);
    result = sheet_load_xlsx(s, f, &notes, &kept);
    fclose(f);
    CHECK(result == 0);
    sheet_recalc(s);
    CHECK(notes == (XLSX_TRUNCATED | XLSX_MORE_SHEETS | XLSX_VALUES_KEPT));
    CHECK(kept == 2);

    INPUT("A1", L"Name");
    INPUT("B1", L"Rich & more");
    INPUT("C1", L"a\x00E7\x00E3o \x20AC");
    INPUT("D1", L"'12");
    SHOWN("D1", L"12");

    INPUT("A2", L"1234.5");
    SHOWN("A2", L"1234.500");
    CHECK(fmt(s, "A2").bold && !fmt(s, "A2").italic && fmt(s, "A2").decimals == 3);
    SHOWN("B2", L"12.5%");
    CHECK(!fmt(s, "B2").bold && fmt(s, "B2").italic && fmt(s, "B2").align == ALIGN_CENTER);
    CHECK(fmt(s, "B2").percent && fmt(s, "B2").decimals == 1);
    SHOWN("C2", L"45291");
    CHECK(fmt(s, "C2").decimals == DECIMALS_GENERAL && !fmt(s, "C2").percent);
    SHOWN("D2", L"50.00%");
    CHECK(fmt(s, "D2").align == ALIGN_RIGHT);
    INPUT("E2", L"TRUE");
    INPUT("F2", L"one\r\ntwo");

    INPUT("A3", L"=SUM(A2:A2)*2");
    SHOWN("A3", L"2469");
    INPUT("B3", L"=A3+1");
    INPUT("B4", L"=A4+1");
    INPUT("B5", L"=A5+1");
    SHOWN("B5", L"8");
    INPUT("A4", L"0.3");

    INPUT("C5", L"99");
    INPUT("D5", L"hix");
    INPUT("E5", L"=CONCAT(\"a\",\"b\")");
    SHOWN("E5", L"ab");
    INPUT("F5", L"inline <text>");

    CHECK(at(s, "A6") && !at(s, "A6")->input && fmt(s, "A6").decimals == 2);
    INPUT("B6", L"=1/0");
    SHOWN("B6", L"#DIV/0!");
    INPUT("A7", L"10");
    INPUT("B7", L"20");

    CHECK(s->colwidth[0] == 0);
    CHECK(s->colwidth[1] == 169 && s->colwidth[2] == 169);
    CHECK(s->colwidth[3] == 0);
    sheet_clear(s);
}

static void
round_trip(const char *path)
{
    static SHEET sheet, back;
    SHEET *s = &sheet;
    FILE *f;
    FORMAT bold3;
    int notes, kept, result;

    sheet_init(s);
    sheet_set_input(s, 0, 0, L"10");
    sheet_set_input(s, 1, 0, L"20.25");
    sheet_set_input(s, 2, 0, L"=SUM(A1:A2)");
    sheet_set_input(s, 3, 0, L"=A1/0");
    sheet_set_input(s, 4, 0, L"=CONCAT(\"x\",A1)&concatenate(\"y\")");
    sheet_set_input(s, 5, 0, L"=if(a1>5,\"big & <small>\",\"no\")");
    sheet_set_input(s, 6, 0, L"=A1>5");
    sheet_set_input(s, 7, 0, L"=SUM(");
    sheet_set_input(s, 0, 1, L"'007");
    sheet_set_input(s, 1, 1, L"a\"b & c<d>");
    sheet_set_input(s, 2, 1, L"line1\nline2\rx_x0041_y");
    sheet_set_input(s, 3, 1, L"\x00E7\x20AC");
    sheet_set_input(s, 4, 1, L"FALSE");
    sheet_set_input(s, 5, 1, L"50%");
    sheet_set_input(s, 6, 1, L"0.1");
    sheet_set_input(s, 7, 1, L"1E+300");
    sheet_set_input(s, 1023, 63, L"last");
    memset(&bold3, 0, sizeof(bold3));
    bold3.bold = 1;
    bold3.italic = 1;
    bold3.align = ALIGN_CENTER;
    bold3.decimals = 3;
    sheet_set_format(s, 1, 0, &bold3);
    bold3.bold = 0;
    bold3.italic = 0;
    bold3.align = ALIGN_LEFT;
    bold3.decimals = 1;
    bold3.percent = 1;
    sheet_set_format(s, 9, 2, &bold3);
    s->colwidth[1] = 150;
    s->colwidth[5] = 20;
    sheet_recalc(s);

    f = fopen(path, "wb");
    CHECK(f != NULL);
    CHECK(sheet_save_xlsx(s, f) == 0);
    fclose(f);

    sheet_init(&back);
    f = fopen(path, "rb");
    result = sheet_load_xlsx(&back, f, &notes, &kept);
    fclose(f);
    CHECK(result == 0);
    CHECK(notes == 0 && kept == 0);
    sheet_recalc(&back);
    s = &back;
    INPUT("A1", L"10");
    INPUT("A2", L"20.25");
    SHOWN("A2", L"20.250");
    CHECK(fmt(s, "A2").bold && fmt(s, "A2").italic && fmt(s, "A2").align == ALIGN_CENTER);
    INPUT("A3", L"=SUM(A1:A2)");
    SHOWN("A3", L"30.25");
    INPUT("A4", L"=A1/0");
    INPUT("A5", L"=CONCAT(\"x\",A1)&CONCATENATE(\"y\")");
    SHOWN("A5", L"x10y");
    INPUT("A6", L"=IF(A1>5,\"big & <small>\",\"no\")");   /* in capitals */
    SHOWN("A6", L"big & <small>");
    SHOWN("A7", L"TRUE");
    /* a formula that does not parse is written as its text */
    INPUT("A8", L"'=SUM(");
    SHOWN("A8", L"=SUM(");
    INPUT("B1", L"'007");
    INPUT("B2", L"a\"b & c<d>");
    INPUT("B3", L"line1\nline2\rx_x0041_y");
    INPUT("B4", L"\x00E7\x20AC");
    INPUT("B5", L"FALSE");
    SHOWN("B6", L"50%");
    INPUT("B7", L"0.1");
    INPUT("B8", L"1E+300");
    INPUT("BL1024", L"last");
    CHECK(at(s, "C10") && fmt(s, "C10").percent && fmt(s, "C10").decimals == 1 &&
          fmt(s, "C10").align == ALIGN_LEFT);
    CHECK(back.colwidth[1] == 150 && back.colwidth[5] == 20 && back.colwidth[0] == 0);
    sheet_clear(&sheet);
    sheet_clear(&back);
}

int
main(int argc, char **argv)
{
    if (argc != 3)
    {
        printf("usage: xlsxtest fixture.xlsx written.xlsx\n");
        return 2;
    }
    fixture(argv[1]);
    round_trip(argv[2]);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
