"""Build one F407 flash-resident test set from the original EdgeTX assets."""
import re
import sys
import zlib
from pathlib import Path

import lz4.block

root = Path(__file__).resolve().parent
sys.path.insert(0, str(root / 'gui/colorlcd/lv96'))
from pack_font import repack

language, dest = sys.argv[1:]
if len(language) == 3:
    from font_pair import generate
    generate(root, language, dest, repack)
    sys.exit()
parts = []
rows = []
for idx, name in enumerate(['bold_STD', 'XXS', 'XS', 'L', 'bold_XL']):
    path = root / f'fonts/lvgl/std/lv_font_{language.lower()}_{name}.c'
    source = path.read_text()
    new = repack(source, True)
    size = int(re.search(r'uncomp_size = (\d+)', source)[1])
    prefix = int(re.search(r'glyph_bitmap = (\d+)', source)[1])
    def block(s):
        return bytes.fromhex(''.join(re.findall(r'0x(..)', s.split('};')[0])))
    raw = lz4.block.decompress(block(source), uncompressed_size=size)
    if prefix > 8192 or '.deflated = 1' not in new:
        raise ValueError(path)
    parts.append(new.split('static const uint8_t lz4FontData[] __FLASH = ')[1].split('};')[0])
    rows.append(f'{{data{idx}, sizeof(data{idx}), {size}, {prefix}, {zlib.crc32(raw[:8192])}u, {zlib.crc32(raw[8192:])}u}}')
with Path(dest).open('w') as f:
    print(f'static const char language[] = "{language}";', file=f)
    for i, data in enumerate(parts):
        print(f'static const uint8_t data{i}[] = ' + data + '};', file=f)
    print('static const Asset assets[] = {' + ','.join(rows) + '};', file=f)
