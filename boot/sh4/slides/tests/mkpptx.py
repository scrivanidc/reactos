# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Presentation: a PowerPoint presentation as PowerPoint writes
#              one, for pptxtest.c
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# python3 mkpptx.py <dir>: <dir>/foreign.pptx. What PowerPoint puts in a
# presentation and pptx.c must read through: the theme's colors and the
# master's color map, a background of the master (bgRef), of a layout and
# of a slide (a color of the scheme, a gradient), lumMod and lumOff,
# bullets inherited and none, a line break, mc:AlternateContent, a group,
# a table, footer placeholders, pictures (PNG, and an EMF that is not
# read), 16:9 slides. pptxtest.c knows what each slide must become.

import struct
import sys
import zipfile
import zlib

A = 'http://schemas.openxmlformats.org/drawingml/2006/main'
R = 'http://schemas.openxmlformats.org/officeDocument/2006/relationships'
P = 'http://schemas.openxmlformats.org/presentationml/2006/main'
MC = 'http://schemas.openxmlformats.org/markup-compatibility/2006'
NS = f'xmlns:a="{A}" xmlns:r="{R}" xmlns:p="{P}"'
HEAD = '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\r\n'
RT = 'http://schemas.openxmlformats.org/officeDocument/2006/relationships/'
PKG = 'http://schemas.openxmlformats.org/package/2006/relationships'


def png(w, h, color):
    raw = b''.join(b'\0' + bytes(color) * w for _ in range(h))

    def chunk(kind, data):
        c = kind + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xFFFFFFFF)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def rels(items):
    out = HEAD + f'<Relationships xmlns="{PKG}">'
    for rid, kind, target in items:
        out += f'<Relationship Id="{rid}" Type="{RT}{kind}" Target="{target}"/>'
    return out + '</Relationships>'


GROUP = ('<p:nvGrpSpPr><p:cNvPr id="1" name=""/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>'
         '<p:grpSpPr><a:xfrm><a:off x="0" y="0"/><a:ext cx="0" cy="0"/><a:chOff x="0" y="0"/>'
         '<a:chExt cx="0" cy="0"/></a:xfrm></p:grpSpPr>')


def sp(sid, ph, paras, box=None, txbox=False):
    """paras: a list of (level, runs or None, ppr extra); runs: list of (text, rpr children)"""
    nv = '<p:cNvSpPr txBox="1"/>' if txbox else '<p:cNvSpPr><a:spLocks noGrp="1"/></p:cNvSpPr>'
    spr = '<p:spPr/>'
    if box:
        spr = (f'<p:spPr><a:xfrm><a:off x="{box[0]}" y="{box[1]}"/><a:ext cx="{box[2]}" '
               f'cy="{box[3]}"/></a:xfrm><a:prstGeom prst="rect"><a:avLst/></a:prstGeom></p:spPr>')
    out = (f'<p:sp><p:nvSpPr><p:cNvPr id="{sid}" name="Shape {sid}"/>{nv}<p:nvPr>{ph}</p:nvPr>'
           f'</p:nvSpPr>{spr}<p:txBody><a:bodyPr/><a:lstStyle/>')
    for level, runs, extra in paras:
        lvl = f' lvl="{level}"' if level else ''
        out += '<a:p>'
        if lvl or extra:
            out += f'<a:pPr{lvl}>{extra}</a:pPr>' if extra else f'<a:pPr{lvl}/>'
        for text, rpr in runs or []:
            if text is None:
                out += '<a:br><a:rPr lang="en-US"/></a:br>'
                continue
            out += f'<a:r><a:rPr lang="en-US" dirty="0">{rpr}</a:rPr><a:t>{text}</a:t></a:r>'
        out += '<a:endParaRPr lang="en-US" dirty="0"/></a:p>'
    return out + '</p:txBody></p:sp>'


def pic(sid, rid, x, y, cx, cy, ph=''):
    return (f'<p:pic><p:nvPicPr><p:cNvPr id="{sid}" name="Picture {sid}"/><p:cNvPicPr>'
            f'<a:picLocks noChangeAspect="1"/></p:cNvPicPr><p:nvPr>{ph}</p:nvPr></p:nvPicPr>'
            f'<p:blipFill><a:blip r:embed="{rid}"><a:extLst><a:ext uri="{{28A0092B-C50C-407E-'
            f'A947-70E740481C1C}}"/></a:extLst></a:blip><a:stretch><a:fillRect/></a:stretch>'
            f'</p:blipFill><p:spPr><a:xfrm><a:off x="{x}" y="{y}"/><a:ext cx="{cx}" cy="{cy}"/>'
            f'</a:xfrm><a:prstGeom prst="rect"><a:avLst/></a:prstGeom></p:spPr></p:pic>')


def slide(shapes, bg=''):
    return (HEAD + f'<p:sld {NS} xmlns:mc="{MC}"><p:cSld>{bg}<p:spTree>{GROUP}{shapes}'
            '</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>')


TITLE = '<p:ph type="title"/>'
BODY = '<p:ph idx="1"/>'
GRAY = ('<a:solidFill><a:schemeClr val="tx1"><a:lumMod val="75000"/><a:lumOff val="25000"/>'
        '</a:schemeClr></a:solidFill>')
WHITE = '<a:solidFill><a:srgbClr val="FFFFFF"/></a:solidFill>'


def build(path):
    slides = []
    # 1: a title slide; entities in the text
    slides.append((1, slide(sp(2, '<p:ph type="ctrTitle"/>', [(0, [('Quarterly Review', '')], '')]) +
                            sp(3, '<p:ph type="subTitle" idx="1"/>',
                               [(0, [('Team &amp; Results &lt;2026&gt;', '')], '')])), []))
    # 2: title and content: inherited bullets, levels, a line break, a
    # title of the scheme's text color made lighter
    slides.append((2, slide(sp(2, TITLE, [(0, [('Agenda', GRAY)], '')]) +
                            sp(3, BODY, [(0, [('First point', '')], ''),
                                         (1, [('Detail one', '')], ''),
                                         (1, [('Detail two', ''), (None, ''), ('continued', '')], ''),
                                         (0, [('Second point', '')], '')])), []))
    # 3: the slide's background a color of the scheme, white text
    slides.append((2, slide(sp(2, TITLE, [(0, [('Blue', WHITE)], '')]) +
                            sp(3, BODY, [(0, [('White text', WHITE)], '')]),
                            '<p:bg><p:bgPr><a:solidFill><a:schemeClr val="accent1"/></a:solidFill>'
                            '<a:effectLst/></p:bgPr></p:bg>'), []))
    # 4: a picture with a caption
    slides.append((3, slide(pic(4, 'rId2', 2000000, 500000, 6000000, 3750000,
                                '<p:ph type="pic" idx="1"/>') +
                            sp(2, TITLE, [(0, [('A caption', '')], '')])),
                   [('rId2', 'image', '../media/image1.png')]))
    # 5: a blank slide of a large picture
    slides.append((4, slide(pic(2, 'rId2', 0, 0, 12192000, 6858000)),
                   [('rId2', 'image', '../media/image2.png')]))
    # 6: what is read through: the fallback of an alternate content, a
    # group, a table, the footer left out; the largest picture an EMF
    alt = (f'<mc:AlternateContent><mc:Choice Requires="p14">' +
           sp(4, '', [(0, [('CHOICE', '')], '')], txbox=True) +
           '</mc:Choice><mc:Fallback>' + sp(4, '', [(0, [('Fallback text', '')], '')], txbox=True) +
           '</mc:Fallback></mc:AlternateContent>')
    group = ('<p:grpSp><p:nvGrpSpPr><p:cNvPr id="5" name="Group"/><p:cNvGrpSpPr/><p:nvPr/>'
             '</p:nvGrpSpPr><p:grpSpPr/>' + sp(6, '', [(0, [('In a group', '')], '')], txbox=True) +
             '</p:grpSp>')
    cell = '<a:tc><a:txBody><a:bodyPr/><a:lstStyle/><a:p><a:r><a:rPr lang="en-US"/><a:t>{}</a:t></a:r></a:p></a:txBody><a:tcPr/></a:tc>'
    table = ('<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id="7" name="Table"/><p:cNvGraphicFramePr>'
             '<a:graphicFrameLocks noGrp="1"/></p:cNvGraphicFramePr><p:nvPr/></p:nvGraphicFramePr>'
             '<p:xfrm><a:off x="0" y="0"/><a:ext cx="100" cy="100"/></p:xfrm><a:graphic>'
             '<a:graphicData uri="http://schemas.openxmlformats.org/drawingml/2006/table"><a:tbl>'
             '<a:tblPr/><a:tblGrid><a:gridCol w="50"/><a:gridCol w="50"/></a:tblGrid>'
             '<a:tr h="50">' + cell.format('A') + cell.format('B') + '</a:tr>'
             '<a:tr h="50">' + cell.format('C') + cell.format('D') + '</a:tr>'
             '</a:tbl></a:graphicData></a:graphic></p:graphicFrame>')
    footer = (sp(8, '<p:ph type="ftr" idx="11"/>', [(0, [('Footer', '')], '')]) +
              '<p:sp><p:nvSpPr><p:cNvPr id="9" name="Number"/><p:cNvSpPr/><p:nvPr>'
              '<p:ph type="sldNum" idx="12"/></p:nvPr></p:nvSpPr><p:spPr/><p:txBody><a:bodyPr/>'
              '<a:p><a:fld id="{B6F15528-21DE-4FAA-801E-634DDDAF4B2B}" type="slidenum">'
              '<a:rPr lang="en-US"/><a:t>6</a:t></a:fld></a:p></p:txBody></p:sp>')
    slides.append((2, slide(sp(2, TITLE, [(0, [('Mixed', '')], '')]) + alt + group + table + footer +
                            pic(10, 'rId2', 0, 0, 1000000, 1000000) +
                            pic(11, 'rId3', 0, 0, 8000000, 5000000)),
                   [('rId2', 'image', '../media/image1.png'), ('rId3', 'image', '../media/image3.emf')]))
    # 7: the background of the layout, no bullets
    slides.append((5, slide(sp(2, TITLE, [(0, [('Dark', '')], '')]) +
                            sp(3, BODY, [(0, [('Light on dark', '')], '<a:buNone/>')])), []))
    # 8: a gradient background (its first color)
    slides.append((2, slide(sp(2, TITLE, [(0, [('Gradient', '')], '')]),
                            '<p:bg><p:bgPr><a:gradFill><a:gsLst><a:gs pos="0"><a:srgbClr val="FF0000"/>'
                            '</a:gs><a:gs pos="100000"><a:srgbClr val="0000FF"/></a:gs></a:gsLst>'
                            '<a:lin ang="5400000"/></a:gradFill><a:effectLst/></p:bgPr></p:bg>'), []))

    z = zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED)
    ct = (HEAD + '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
          '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
          '<Default Extension="xml" ContentType="application/xml"/>'
          '<Default Extension="png" ContentType="image/png"/>'
          '<Default Extension="emf" ContentType="image/x-emf"/>'
          '<Override PartName="/ppt/presentation.xml" ContentType="application/vnd.openxmlformats-'
          'officedocument.presentationml.presentation.main+xml"/></Types>')
    z.writestr('[Content_Types].xml', ct)
    z.writestr('_rels/.rels', rels([('rId1', 'officeDocument', 'ppt/presentation.xml'),
                                    ('rId3', 'extended-properties', 'docProps/app.xml')]))
    z.writestr('docProps/app.xml', HEAD + '<Properties xmlns="http://schemas.openxmlformats.org/'
               'officeDocument/2006/extended-properties"><Application>Microsoft Office PowerPoint'
               '</Application></Properties>')
    ids = ''.join(f'<p:sldId id="{256 + i}" r:id="rId{10 + i}"/>' for i in range(len(slides)))
    z.writestr('ppt/presentation.xml', HEAD + f'<p:presentation {NS}><p:sldMasterIdLst>'
               '<p:sldMasterId id="2147483648" r:id="rId1"/></p:sldMasterIdLst>'
               f'<p:sldIdLst>{ids}</p:sldIdLst><p:sldSz cx="12192000" cy="6858000"/>'
               '<p:notesSz cx="6858000" cy="9144000"/></p:presentation>')
    z.writestr('ppt/_rels/presentation.xml.rels',
               rels([('rId1', 'slideMaster', 'slideMasters/slideMaster1.xml')] +
                    [(f'rId{10 + i}', 'slide', f'slides/slide{i + 1}.xml') for i in range(len(slides))]))
    z.writestr('ppt/theme/theme1.xml', HEAD + f'<a:theme xmlns:a="{A}" name="Office Theme">'
               '<a:themeElements><a:clrScheme name="Office">'
               '<a:dk1><a:sysClr val="windowText" lastClr="000000"/></a:dk1>'
               '<a:lt1><a:sysClr val="window" lastClr="FFFFFF"/></a:lt1>'
               '<a:dk2><a:srgbClr val="44546A"/></a:dk2><a:lt2><a:srgbClr val="E7E6E6"/></a:lt2>'
               '<a:accent1><a:srgbClr val="4472C4"/></a:accent1><a:accent2><a:srgbClr val="ED7D31"/></a:accent2>'
               '<a:accent3><a:srgbClr val="A5A5A5"/></a:accent3><a:accent4><a:srgbClr val="FFC000"/></a:accent4>'
               '<a:accent5><a:srgbClr val="5B9BD5"/></a:accent5><a:accent6><a:srgbClr val="70AD47"/></a:accent6>'
               '<a:hlink><a:srgbClr val="0563C1"/></a:hlink><a:folHlink><a:srgbClr val="954F72"/></a:folHlink>'
               '</a:clrScheme></a:themeElements></a:theme>')
    z.writestr('ppt/slideMasters/slideMaster1.xml', HEAD + f'<p:sldMaster {NS}><p:cSld><p:bg>'
               '<p:bgRef idx="1001"><a:schemeClr val="bg1"/></p:bgRef></p:bg><p:spTree>' + GROUP +
               '</p:spTree></p:cSld><p:clrMap bg1="lt1" tx1="dk1" bg2="lt2" tx2="dk2" accent1="accent1" '
               'accent2="accent2" accent3="accent3" accent4="accent4" accent5="accent5" accent6="accent6" '
               'hlink="hlink" folHlink="folHlink"/></p:sldMaster>')
    z.writestr('ppt/slideMasters/_rels/slideMaster1.xml.rels',
               rels([('rId1', 'theme', '../theme/theme1.xml')]))
    layouts = [('title', ''), ('obj', ''), ('picTx', ''), ('blank', ''),
               ('obj', '<p:bg><p:bgPr><a:solidFill><a:srgbClr val="202020"/></a:solidFill>'
                       '<a:effectLst/></p:bgPr></p:bg>')]
    for i, (kind, bg) in enumerate(layouts):
        z.writestr(f'ppt/slideLayouts/slideLayout{i + 1}.xml',
                   HEAD + f'<p:sldLayout {NS} type="{kind}" preserve="1"><p:cSld>{bg}<p:spTree>' +
                   GROUP + '</p:spTree></p:cSld></p:sldLayout>')
        z.writestr(f'ppt/slideLayouts/_rels/slideLayout{i + 1}.xml.rels',
                   rels([('rId1', 'slideMaster', '../slideMasters/slideMaster1.xml')]))
    for i, (layout, xml, extra) in enumerate(slides):
        z.writestr(f'ppt/slides/slide{i + 1}.xml', xml)
        z.writestr(f'ppt/slides/_rels/slide{i + 1}.xml.rels',
                   rels([('rId1', 'slideLayout', f'../slideLayouts/slideLayout{layout}.xml')] + extra))
    z.writestr('ppt/media/image1.png', png(320, 200, (200, 40, 40)))
    z.writestr('ppt/media/image2.png', png(800, 600, (40, 160, 40)))
    z.writestr('ppt/media/image3.emf', b'\x01\x00\x00\x00' + b'\x00' * 100)
    z.close()


if __name__ == '__main__':
    build(sys.argv[1] + '/foreign.pptx')
