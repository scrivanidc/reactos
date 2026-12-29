#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Spreadsheet: a workbook as Excel writes one, for xlsxtest.c
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# python3 mkxlsx.py out.xlsx: two worksheets, the first one found through
# the relationships (not at sheet1.xml), shared strings with a rich text
# and a phonetic run, shared formulas, custom number formats, fonts,
# alignment, column widths, a function calc.c lacks, a reference to the
# other sheet, an _x000D_ escape and a cell past column BL.
#

import sys
import zipfile

MAIN = 'http://schemas.openxmlformats.org/spreadsheetml/2006/main'
REL = 'http://schemas.openxmlformats.org/officeDocument/2006/relationships'
PKG = 'http://schemas.openxmlformats.org/package/2006/relationships'

parts = {
    '[Content_Types].xml':
        '<?xml version="1.0" encoding="UTF-8"?>'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
        '<Default Extension="xml" ContentType="application/xml"/></Types>',
    '_rels/.rels':
        '<?xml version="1.0" encoding="UTF-8"?>'
        f'<Relationships xmlns="{PKG}">'
        f'<Relationship Id="rId1" Type="{REL}/officeDocument" Target="xl/workbook.xml"/>'
        '</Relationships>',
    'xl/workbook.xml':
        '<?xml version="1.0" encoding="UTF-8"?>'
        f'<x:workbook xmlns:x="{MAIN}" xmlns:r="{REL}"><x:sheets>'
        '<x:sheet name="Data" sheetId="1" r:id="rId7"/>'
        '<x:sheet name="Other" sheetId="2" r:id="rId8"/>'
        '</x:sheets></x:workbook>',
    'xl/_rels/workbook.xml.rels':
        '<?xml version="1.0" encoding="UTF-8"?>'
        f'<Relationships xmlns="{PKG}">'
        f'<Relationship Id="rId8" Type="{REL}/worksheet" Target="worksheets/sheet1.xml"/>'
        f'<Relationship Id="rId7" Type="{REL}/worksheet" Target="/xl/worksheets/data.xml"/>'
        f'<Relationship Id="rId3" Type="{REL}/sharedStrings" Target="sharedStrings.xml"/>'
        f'<Relationship Id="rId4" Type="{REL}/styles" Target="styles.xml"/>'
        '</Relationships>',
    'xl/sharedStrings.xml':
        '<?xml version="1.0" encoding="UTF-8"?>'
        f'<sst xmlns="{MAIN}" count="5" uniqueCount="5">'
        '<si><t>Name</t></si>'
        '<si><r><rPr><b/></rPr><t>Ri</t></r><r><t xml:space="preserve">ch &amp; more</t></r>'
        '<rPh sb="0" eb="1"><t>PHONETIC</t></rPh></si>'
        '<si><t>a&#xE7;&#227;o \xe2\x82\xac</t></si>'
        '<si><t>12</t></si>'
        '<si><t>one_x000D__x000A_two</t></si>'
        '</sst>',
    'xl/styles.xml':
        '<?xml version="1.0" encoding="UTF-8"?>'
        f'<styleSheet xmlns="{MAIN}">'
        '<numFmts count="3"><numFmt numFmtId="164" formatCode="#,##0.000"/>'
        '<numFmt numFmtId="165" formatCode="0.0%"/>'
        '<numFmt numFmtId="166" formatCode="dd/mm/yyyy"/></numFmts>'
        '<fonts count="3"><font><sz val="11"/></font><font><b/><sz val="11"/></font>'
        '<font><b val="0"/><i/></font></fonts>'
        '<cellStyleXfs count="1"><xf numFmtId="0" fontId="1"/></cellStyleXfs>'
        '<cellXfs count="6">'
        '<xf numFmtId="0" fontId="0"/>'
        '<xf numFmtId="164" fontId="1" applyNumberFormat="1"/>'
        '<xf numFmtId="165" fontId="2"><alignment horizontal="center"/></xf>'
        '<xf numFmtId="166" fontId="0"/>'
        '<xf numFmtId="10" fontId="0"><alignment horizontal="right" vertical="top"/></xf>'
        '<xf numFmtId="2" fontId="0"/>'
        '</cellXfs>'
        '<dxfs count="1"><dxf><font><b/></font><numFmt numFmtId="2" formatCode="0.00"/></dxf></dxfs>'
        '</styleSheet>',
    'xl/worksheets/data.xml':
        '<?xml version="1.0" encoding="UTF-8"?>'
        f'<worksheet xmlns="{MAIN}" xmlns:r="{REL}">'
        '<sheetFormatPr defaultRowHeight="15"/>'
        '<cols><col min="2" max="3" width="20.7109375" customWidth="1"/>'
        '<col min="4" max="4" width="8.43"/></cols>'
        '<sheetData>'
        '<row r="1"><c r="A1" t="s"><v>0</v></c><c r="B1" t="s"><v>1</v></c>'
        '<c r="C1" t="s"><v>2</v></c><c r="D1" t="s"><v>3</v></c></row>'
        '<row r="2"><c r="A2" s="1"><v>1234.5</v></c><c r="B2" s="2"><v>0.125</v></c>'
        '<c r="C2" s="3"><v>45291</v></c><c r="D2" s="4"><v>0.5</v></c>'
        '<c r="E2" t="b"><v>1</v></c><c r="F2" t="s"><v>4</v></c></row>'
        '<row r="3"><c r="A3"><f>SUM(A2:A2)*2</f><v>2469</v></c>'
        '<c r="B3"><f t="shared" ref="B3:B5" si="0">A3+1</f><v>2470</v></c></row>'
        '<row r="4"><c r="A4"><v>0.30000000000000004</v></c>'
        '<c r="B4"><f t="shared" si="0"/><v>1.3</v></c></row>'
        '<row r="5"><c r="A5"><v>7</v></c><c r="B5"><f t="shared" si="0"/><v>8</v></c>'
        '<c r="C5"><f>VLOOKUP(A5,A2:B4,2,FALSE)</f><v>99</v></c>'
        '<c r="D5" t="str"><f>Other!A1&amp;"x"</f><v>hix</v></c>'
        '<c r="E5"><f>_xlfn.CONCAT("a","b")</f><v>0</v></c>'
        '<c r="F5" t="inlineStr"><is><t>inline &lt;text&gt;</t></is></c></row>'
        '<row r="6"><c r="A6" s="5"/><c r="B6" t="e"><f>1/0</f><v>#DIV/0!</v></c>'
        '<c r="BM6"><v>1</v></c></row>'
        '<row r="7"><c><v>10</v></c><c><v>20</v></c></row>'
        '</sheetData></worksheet>',
    'xl/worksheets/sheet1.xml':
        '<?xml version="1.0" encoding="UTF-8"?>'
        f'<worksheet xmlns="{MAIN}"><sheetData><row r="1"><c r="A1" t="inlineStr">'
        '<is><t>hi</t></is></c></row></sheetData></worksheet>',
}

with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as z:
    for name, text in parts.items():
        data = text.encode('latin-1') if '\xe2' in text else text.encode('utf-8')
        z.writestr(name, data)
