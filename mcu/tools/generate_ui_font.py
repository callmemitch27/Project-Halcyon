"""Project Halcyon's menu font: 5x7 letters with two rows for descenders, normal and bold.

Draws components/ui/ui_font.c and ui_font_bold.c. Each glyph is its rows from the top,
'#' for ink. Run it after changing a letter: python3 tools/generate_ui_font.py
"""
from pathlib import Path

GLYPHS = {
    'A':'.##./#..#/#..#/####/#..#/#..#/#..#','B':'###./#..#/#..#/###./#..#/#..#/###.','C':'.##./#..#/#.../#.../#.../#..#/.##.',
    'D':'###./#..#/#..#/#..#/#..#/#..#/###.','E':'####/#.../#.../###./#.../#.../####','F':'####/#.../#.../###./#.../#.../#...',
    'G':'.###/#.../#.../#.##/#..#/#..#/.###','H':'#..#/#..#/#..#/####/#..#/#..#/#..#','I':'###/.#./.#./.#./.#./.#./###',
    'J':'..##/...#/...#/...#/...#/#..#/.##.','K':'#..#/#.#./##../#.../##../#.#./#..#','L':'#.../#.../#.../#.../#.../#.../####',
    'M':'#...#/##.##/#.#.#/#.#.#/#...#/#...#/#...#','N':'#...#/##..#/##..#/#.#.#/#..##/#..##/#...#','O':'.##./#..#/#..#/#..#/#..#/#..#/.##.',
    'P':'###./#..#/#..#/###./#.../#.../#...','Q':'.##./#..#/#..#/#..#/#..#/#.#./.#.#','R':'###./#..#/#..#/###./#.#./#..#/#..#',
    'S':'.###/#.../#.../.##./...#/...#/###.','T':'#####/..#../..#../..#../..#../..#../..#..','U':'#..#/#..#/#..#/#..#/#..#/#..#/.##.',
    'V':'#...#/#...#/#...#/#...#/.#.#./.#.#./..#..','W':'#...#/#...#/#...#/#.#.#/#.#.#/##.##/#...#','X':'#...#/#...#/.#.#./..#../.#.#./#...#/#...#',
    'Y':'#...#/#...#/.#.#./..#../..#../..#../..#..','Z':'####/...#/..#./.##./.#../#.../####',
    'a':'.../.../.##./...#/.###/#..#/.###','b':'#.../#.../###./#..#/#..#/#..#/###.','c':'.../.../.##/#../#../#../.##','d':'...#/...#/.###/#..#/#..#/#..#/.###',
    'e':'..../..../.##./#..#/####/#.../.###','f':'.##/#../###/#../#../#../#..','g':'..../..../.###/#..#/#..#/#..#/.###/...#/.##.',
    'h':'#.../#.../###./#..#/#..#/#..#/#..#','i':'#/./#/#/#/#/#','j':'.#/../.#/.#/.#/.#/.#/.#/#.','k':'#.../#.../#..#/#.#./##../#.#./#..#','l':'#./#./#./#./#./#./.#',
    'm':'...../...../####./#.#.#/#.#.#/#.#.#/#.#.#','n':'..../..../###./#..#/#..#/#..#/#..#','o':'..../..../.##./#..#/#..#/#..#/.##.',
    'p':'..../..../###./#..#/#..#/#..#/###./#.../#...','q':'..../..../.###/#..#/#..#/#..#/.###/...#/...#','r':'.../.../#.#/##./#../#../#..',
    's':'..../..../.###/#.../.##./...#/###.','t':'#../#../###/#../#../#../.##','u':'..../..../#..#/#..#/#..#/#..#/.###','v':'...../...../#...#/#...#/.#.#./.#.#./..#..',
    'w':'...../...../#...#/#.#.#/#.#.#/#.#.#/.#.#.','x':'..../..../#..#/#..#/.##./#..#/#..#','y':'..../..../#..#/#..#/#..#/#..#/.###/...#/.##.','z':'..../..../####/..#./.#../#.../####',
    '0':'.##./#..#/#..#/#..#/#..#/#..#/.##.','1':'.#./##./.#./.#./.#./.#./###','2':'.##./#..#/...#/..#./.#../#.../####','3':'###./...#/...#/.##./...#/...#/###.',
    '4':'#..#/#..#/#..#/####/...#/...#/...#','5':'####/#.../###./...#/...#/#..#/.##.','6':'.##./#.../#.../###./#..#/#..#/.##.','7':'####/...#/...#/..#./..#./.#../.#..',
    '8':'.##./#..#/#..#/.##./#..#/#..#/.##.','9':'.##./#..#/#..#/.###/...#/...#/.##.',
    '.':'./././././#/#','…':'...../...../...../...../...../...../#.#.#',':':'././#/./././#',"'":'#/#',"-":'.../.../.../###','/':'...#/...#/..#./..#./.#../#.../#...','&':'.##../#..../#..../.##.#/#..#./#..#./.##.#',
    '(':'.#/#./#./#./#./#./.#',')':'#./.#/.#/.#/.#/.#/#.','!':'#/#/#/#/#/./#','+':'.../.../.#./###/.#.',',':'../../../../../.#/.#/#.','x':'..../..../#..#/#..#/.##./#..#/#..#','×':'..../..../#..#/.##./.##./#..#',
    '"':'#.#/#.#','#':'...../.#.#./#####/.#.#./#####/.#.#.','$':'..#../.####/#.#../.###./..#.#/####./..#..','%':'##..#/##..#/...#./..#../.#.../#..##/#..##',
    '*':'.../#.#/.#./#.#',';':'../../.#/../../.#/.#/#.','<':'.../..#/.#./#../.#./..#','=':'.../.../###/.../###',
    '>':'.../#../.#./..#/.#./#..','?':'.##./#..#/...#/..#./.#../..../.#..','@':'.###./#...#/#.###/#.#.#/#.###/#..../.###.','[':'##/#./#./#./#./#./##',
    '\\':'#.../#.../.#../.#../..#./..#./...#',']':'##/.#/.#/.#/.#/.#/##','^':'.#./#.#','_':'..../..../..../..../..../..../..../####',
    '`':'#./.#','{':'..#/.#./.#./#../.#./.#./..#','|':'#/#/#/#/#/#/#/#','}':'#../.#./.#./..#/.#./.#./#..',
    '~':'..../..../.#.#/#.#.',
}
# Bold is the normal letter one pixel thicker; these need their own drawing to stay open.
BOLD = {
    'm': '......../......../#######./##.##.##/##.##.##/##.##.##/##.##.##',
    'M': '##...##/###.###/#######/##.#.##/##...##/##...##/##...##',
    'w': '......../......../##.##.##/##.##.##/##.##.##/##.##.##/.######.',
    'W': '##...##/##...##/##...##/##.#.##/#######/###.###/##...##',
    '#': '......./.##.##./#######/.##.##./#######/.##.##.',
    '%': '##...##/##..##./...##../..##.../.##..../##..##./#...##.',
    '@': '.#####./##...##/##.####/##.#.##/##.####/##...../.#####.',
    '"': '##.##/##.##',
    '*': '...../##.##/.###./##.##',
    '\u2026': '......./......./......./......./......./......./##.##.##',
}
CODES = [chr(c) for c in range(0x20, 0x7F)] + ['\xd7', '\u2026']


def normal(letter):
    if letter == ' ':
        return 4, set()
    rows = GLYPHS[letter].split('/')
    return max(map(len, rows)) + 1, {(x, y) for y, row in enumerate(rows) for x, dot in enumerate(row) if dot == '#'}


def bold(letter):
    if letter == ' ':
        return normal(letter)
    if letter in BOLD:
        rows = BOLD[letter].split('/')
        return max(map(len, rows)) + 1, {(x, y) for y, row in enumerate(rows) for x, dot in enumerate(row) if dot == '#'}
    advance, ink = normal(letter)
    if advance != 5:
        return advance + 1, {(x + d, y) for x, y in ink for d in (0, 1)}
    # Four wide: move the right half out so thicker strokes do not fill the inside.
    ink = {((x if x < 2 else x + 1) + d, y) for x, y in ink for d in (0, 1)}
    for y, row in enumerate(GLYPHS[letter].split('/')):
        if row[1:3] == '##':
            ink |= {(2, y), (3, y)}
    return 7, {(x, y) for x, y in ink if x < 6}


def write(name, path, draw, what):
    bitmap, glyphs = bytearray(), ['    {0},']
    for letter in CODES:
        advance, ink = draw(letter)
        left = min((x for x, _ in ink), default=0)
        top = min((y for _, y in ink), default=0)
        width = max((x for x, _ in ink), default=-1) + 1 - left
        height = max((y for _, y in ink), default=-1) + 1 - top
        assert advance <= 9 and left + width <= advance and top + height <= 9, letter
        glyphs.append(f'    {{.bitmap_index={len(bitmap)},.adv_w={advance * 16},.box_w={width},.box_h={height},'
                      f'.ofs_x={left},.ofs_y={7 - top - height}}},  /* U+{ord(letter):04X} */')
        bits = ''.join('1' if (left + i % width, top + i // width) in ink else '0' for i in range(width * height))
        bits += '0' * (-len(bits) % 8)
        bitmap.extend(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
    lines = [f'/* Generated by tools/generate_ui_font.py: {what}. Do not edit by hand. */', '#include "ui_font.h"', '',
             'LV_FONT_DECLARE(fingfai);', '', 'static const uint8_t Bits[] = {']
    lines += ['    ' + ','.join(f'0x{b:02x}' for b in bitmap[i:i + 18]) + ',' for i in range(0, len(bitmap), 18)]
    lines += ['};', 'static const lv_font_fmt_txt_glyph_dsc_t Glyphs[] = {'] + glyphs
    lines += ['};', f"""static const uint16_t Others[] = {{0, 0x{0x2026 - 0xD7:x}}};
static const lv_font_fmt_txt_cmap_t Map[] = {{
    {{.range_start=0x20,.range_length=95,.glyph_id_start=1,.type=LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY}},
    {{.range_start=0xD7,.range_length=0x{0x2026 - 0xD7 + 1:x},.glyph_id_start=96,.unicode_list=Others,.list_length=2,.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}},
}};
static lv_font_fmt_txt_glyph_cache_t Cache;
static const lv_font_fmt_txt_dsc_t Desc = {{.glyph_bitmap=Bits,.glyph_dsc=Glyphs,.cmaps=Map,.cmap_num=2,.bpp=1,.cache=&Cache}};
const lv_font_t {name} = {{
    .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
    .line_height=9,.base_line=2,.subpx=LV_FONT_SUBPX_NONE,.dsc=&Desc,.fallback=&fingfai
}};"""]
    path.write_text('\n'.join(lines) + '\n')


if __name__ == '__main__':
    folder = Path(__file__).resolve().parents[1] / 'components/ui'
    write('halcyon_ui', folder / 'ui_font.c', normal, 'the menu font')
    write('halcyon_ui_bold', folder / 'ui_font_bold.c', bold, 'the menu font, bold')
