"""Repack the descriptor prefix of an EdgeTX LZ4 font, without changing glyphs."""
import re
import sys
import zlib
from pathlib import Path

import lz4.block


def repack(source, deflate=False):
    start = source.index('{', source.index('lz4FontData[]')) + 1
    end = source.index('};', start)
    block = bytes.fromhex(''.join(re.findall(r'0x([0-9a-fA-F]{2})', source[start:end])))

    def field(name):
        return int(re.search(r'\.' + name + r'\s*=\s*(\d+)', source)[1])

    size = field('uncomp_size')
    limit = field('glyph_bitmap')
    if not 8 <= limit <= size or len(block) != field('comp_size'):
        raise ValueError('Unexpected EdgeTX font layout')
    raw = lz4.block.decompress(block, uncompressed_size=size)
    delta = bytearray(raw)
    for i in range(8, limit):
        delta[i] = (raw[i] - raw[i - 8]) & 255
    packed = lz4.block.compress(delta, mode='high_compression', compression=12,
                                store_size=False)
    codec = 0
    if deflate:
        # Keep the original stream on ties. Different block boundaries
        # can save flash without changing the firmware decoder or assets.
        for window, mem, level in ((15, 8, 9), (15, 9, 9), (15, 8, 8),
                                   (15, 9, 8), (14, 7, 8), (13, 9, 9),
                                   (12, 9, 8), (12, 6, 8), (15, 7, 9),
                                   (13, 8, 8)):
            encoder = zlib.compressobj(level, zlib.DEFLATED, -window, mem)
            alternative = encoder.compress(delta) + encoder.flush()
            if len(alternative) < len(packed):
                packed = alternative
                codec = 1
    check = bytearray(zlib.decompress(packed, -15) if codec else
                      lz4.block.decompress(packed, uncompressed_size=size))
    for i in range(8, limit):
        check[i] = (check[i] + check[i - 8]) & 255
    if check != raw or len(raw) != size:
        raise ValueError('Lossless font verification failed')
    if len(packed) >= len(block):
        return source
    data = '\n'.join(''.join(f'0x{v:02x},' for v in packed[i:i+16])
                     for i in range(0, len(packed), 16))
    tail = re.sub(r'\.comp_size\s*=\s*\d+',
                  f'.delta_stride = 8, .deflated = {codec}, .comp_size = {len(packed)}', source[end:])
    return source[:start] + '\n' + data + '\n' + tail


if __name__ == '__main__':
    src, dst = map(Path, sys.argv[1:3])
    dst.write_text(repack(src.read_text(), '--deflate' in sys.argv))
