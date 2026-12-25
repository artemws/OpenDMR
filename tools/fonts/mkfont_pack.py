#!/usr/bin/env python3
"""Builds the font files the CPS writes to the DM-32 (docs/i18n.en.md 2): the glyphs the firmware's own Roboto fonts
(ASCII, Latin-1) do not have. Today one, "cjk", from Noto Sans SC (OFL):
  17 px      all of GB2312 (6763 hanzi, 682 symbols), for the text lines and as the fallback of every size; Medium:
             Regular's one-pixel strokes looked faint and blurred on the radio
  20 px      the 3755 most used hanzi (han_frequency.txt) and the Chinese punctuation (GB2312 rows 1 and 3), Medium:
             the 20 and 22 px text (the Large menu lists)
  24 px bold the same, for the names (a dual watch path's, the channel grid's)
  32 px bold the 2500 most used and the punctuation, for the large names: a name with another character is drawn
             a size smaller (the firmware's fallback, font_cjk.c)
  and the GB2312 to Unicode table for the names in the codeplug. About 3.9 MB: the rest of the font area is left for
  the characters the CPS adds in the larger sizes.

  py tools/fonts/mkfont_pack.py   -> tools/fonts/build/cjk.bin, written to the radio by the CPS (Languages page)

File layout, little endian (keep in step with src/graphics/font_cjk.c and the CPS):
  0   "DM32FNT1"
  8   u32 file length
  12  u32 CRC-32 of the file from byte 64 on
  16  char name[8]       ASCII, NUL padded: the "font" of the language files that need it
  24  char language[8]   optional: the language these glyphs are drawn for (Han forms differ in zh and ja)
  32  u8 number of fonts, 3 bytes padding
  36  u32 offset of the GB2312 table: 94 x 94 u16 Unicode, row 0xA1.. then column 0xA1.. (0: none); 0: no table
  40  u32 offset of the font table
  44  reserved up to 64
  font table: per font { u32 font offset, u16 glyph count, u8 pixel size, u8 bold }
  font: u16 codes[count] (sorted), padded to 4 bytes, then count x 8 byte records
        { u24 bitmap offset from the font start, u8 width, u8 height, s8 x offset, s8 top of the ink from the baseline,
          u8 advance }, then the bitmaps.
  bitmap: the 4 bit coverage of the ink box, row after row, as bytes:
        0x00 - 0x7F  run of (n & 0x3F) + 1 pixels of 0 (bit 6 clear) or 15 (bit 6 set)
        0x80 - 0xFF  (n & 0x7F) + 1 pixels with their own values, 2 per byte (first in the high nibble), in the bytes
                     that follow
"""
import os
import struct
import zlib

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
TTF = os.path.join(HERE, 'ttf', 'NotoSansSC-GB2312-VF.ttf')
BUILD = os.path.join(HERE, 'build')
HEADER_SIZE = 64
MAGIC = b'DM32FNT1'


def gb2312_table():
    table = []
    for hi in range(0xA1, 0xFF):
        for lo in range(0xA1, 0xFF):
            try:
                table.append(ord(bytes([hi, lo]).decode('gb2312')))
            except UnicodeDecodeError:
                table.append(0)
    return table


def compress(levels):
    out = bytearray()
    literal = []

    def flush():
        while literal:
            part = literal[:128]
            del literal[:128]
            out.append(0x80 | (len(part) - 1))
            packed = part + ([0] if len(part) % 2 else [])
            out.extend((packed[i] << 4) | packed[i + 1] for i in range(0, len(packed), 2))

    i = 0
    while i < len(levels):
        v = levels[i]
        n = 1
        while (i + n < len(levels)) and (levels[i + n] == v) and (n < 64):
            n += 1
        if v in (0, 15) and (n >= 2 or not literal):
            flush()
            out.append((0x40 if v else 0) | (n - 1))
            i += n
        else:
            literal.append(v)
            i += 1
    flush()
    return out


def build_font(size, weight, codes):
    font = ImageFont.truetype(TTF, size)
    font.set_variation_by_name(weight)
    glyphs = []
    bitmap = bytearray()
    for code in codes:
        ch = chr(code)
        advance = int(round(font.getlength(ch)))
        x0, y0, x1, y1 = font.getbbox(ch, anchor='ls')
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        offset = len(bitmap)
        if w and h:
            im = Image.new('L', (w, h), 0)
            ImageDraw.Draw(im).text((-x0, -y0), ch, font=font, fill=255, anchor='ls')
            px = im.load()
            bitmap += compress([(px[x, y] + 8) // 17 for y in range(h) for x in range(w)])
        else:
            w = h = x0 = y0 = 0
        glyphs.append((offset, w, h, x0, y0, advance))

    codes_bytes = struct.pack('<%dH' % len(codes), *codes)
    codes_bytes += b'\0' * (-len(codes_bytes) % 4)
    start = len(codes_bytes) + (8 * len(glyphs))  # bitmap offsets are from the font start
    records = bytearray()
    for offset, w, h, x0, y0, advance in glyphs:
        records += struct.pack('<I', start + offset)[:3] + struct.pack('<BBbbB', w, h, x0, y0, advance)
    return codes_bytes + records + bitmap


def write_file(file_name, pack_name, language, body, entries, table):
    # body starts at HEADER_SIZE: the font table, then the GB2312 table
    table_offset = HEADER_SIZE + len(body)
    body += struct.pack('<%dH' % len(table), *table)
    fonts_offset = HEADER_SIZE + len(body)
    for off, count, size, bold in entries:
        body += struct.pack('<IHBB', off, count, size, bold)

    header = bytearray(MAGIC)
    header += struct.pack('<II', HEADER_SIZE + len(body), zlib.crc32(body) & 0xFFFFFFFF)
    header += pack_name.encode('ascii').ljust(8, b'\0') + language.encode('ascii').ljust(8, b'\0')
    header += struct.pack('<B3xII', len(entries), table_offset, fonts_offset)
    header += bytes(HEADER_SIZE - len(header))

    path = os.path.join(BUILD, file_name)
    with open(path, 'wb') as f:
        f.write(header + body)
    print('%s: %d bytes (%.2f MB)' % (path, len(header) + len(body), (len(header) + len(body)) / 1048576))


COMMON = 3755    # the hanzi of the 20 and 24 px fonts: as many as GB2312 level 1, by use
COMMON_32 = 2500 # of the 32 px one


def by_use(table):
    """The GB2312 hanzi, most used first (han_frequency.txt)"""
    han = set(c for i, c in enumerate(table) if c and ((i // 94) + 0xA1) >= 0xB0)
    with open(os.path.join(HERE, 'han_frequency.txt'), encoding='utf-8') as f:
        order = [ord(ch) for line in f if not line.startswith('#') for ch in line.strip()]
    assert sorted(order) == sorted(han), 'han_frequency.txt: not the GB2312 hanzi'
    return order


def main():
    os.makedirs(BUILD, exist_ok=True)
    table = gb2312_table()
    all_codes = sorted(set(c for c in table if c))
    order = by_use(table)
    # the Chinese punctuation and the full width ASCII: GB2312 rows 0xA1 and 0xA3
    punctuation = set(c for i, c in enumerate(table) if c and ((i // 94) + 0xA1) in (0xA1, 0xA3))
    common = sorted(punctuation | set(order[:COMMON]))
    common_32 = sorted(punctuation | set(order[:COMMON_32]))
    body = bytearray()
    entries = []
    for size, weight, codes in ((17, 'Medium', all_codes), (20, 'Medium', common), (24, 'Bold', common),
                                (32, 'Bold', common_32)):
        data = build_font(size, weight, codes)
        entries.append((HEADER_SIZE + len(body), len(codes), size, weight == 'Bold'))
        body += data
        body += bytes(1) * (-len(body) % 4)
        print('  %d px %s: %d glyphs, %d bytes' % (size, weight, len(codes), len(data)))
    write_file('cjk.bin', 'cjk', '', body, entries, table)


if __name__ == '__main__':
    main()
