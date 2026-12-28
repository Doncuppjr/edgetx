"""Keep original LZ4 sequences and mark safe restart points for GX12 SRAM."""
import re
import zlib
from pathlib import Path
import lz4.block


def cuts(data, size):
    # The first destination has 72 KiB. Later calls retain a 64 KiB prefix.
    p = n = 0
    points = [(0, 0)]

    def length(v):
        nonlocal p
        if v == 15:
            while True:
                x = data[p]
                p += 1
                v += x
                if x != 255:
                    break
        return v

    while p < len(data):
        token = data[p]
        p += 1
        literals = length(token >> 4)
        n += literals
        p += literals
        if p < len(data):
            p += 2
            n += 4 + length(token & 15)
        points.append((p, n))
    assert (p, n) == (len(data), size)
    start = 0
    while start < size:
        limit = start + (8192 if start else 73728)
        p, n = max(q for q in points if q[1] <= limit)
        if n <= start or (n < size and n < 65536):
            raise ValueError('Sequence exceeds available window')
        yield (p, n)
        start = n


def generate(root, tag, dest, repack):
    def payload(s):
        return bytes.fromhex(''.join(re.findall(r'0x(..)', s.split('};')[0])))

    rows = []
    with Path(dest).open('w') as out:
        print(f'static const char language[] = "{tag}";', file=out)
        for i in (range(5) if tag == 'JPA' else (0, 4) if tag[-1] == 'A' else (1, 2, 3)):
            name = ('bold_STD', 'XXS', 'XS', 'L', 'bold_XL')[i]
            s = (root / f'fonts/lvgl/std/lv_font_{tag[:2].lower()}_{name}.c').read_text()
            size = int(re.search(r'uncomp_size = (\d+)', s)[1])
            prefix = int(re.search(r'glyph_bitmap = (\d+)', s)[1])
            orig = payload(s)
            new = repack(s, True)
            assert '.deflated = 1' in new and 8 <= prefix <= 8192
            raw = lz4.block.decompress(orig, uncompressed_size=size)
            for key, data in [('lz', orig), ('df', payload(new))]:
                print(f'static const uint8_t {key}{i}[] = {{', file=out)
                for j in range(0, len(data), 32):
                    print(','.join(map(str, data[j:j+32])) + ',', file=out)
                print('};', file=out)
            print(f'static const Cut c{i}[] = {{', file=out)
            for off, pos in cuts(orig, size):
                print(f'{{{off},{pos}}},', file=out)
            print('};', file=out)
            rows.append(f'{{{i}, lz{i}, sizeof(lz{i}), df{i}, sizeof(df{i}), c{i}, '
                        f'{size}, {prefix}, {zlib.crc32(raw[:8192])}u, {zlib.crc32(raw[8192:])}u}}')
        print('static const Asset assets[] = {' + ','.join(rows) + '};', file=out)
