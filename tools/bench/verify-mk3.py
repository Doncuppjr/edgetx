import struct
import sys
from pathlib import Path

def firmware_blocks(path):
    data = Path(path).read_bytes()
    assert len(data) % 512 == 0, path
    blocks = {}
    for offset in range(0, len(data), 512):
        first, second, flags, address, size = struct.unpack_from('<5I', data, offset)
        last, = struct.unpack_from('<I', data, offset + 508)
        assert (first, second, last) == (0x0A324655, 0x9E5D5157, 0x0AB16F30), (path, offset)
        if not flags & 1:
            assert size == 256 and address not in blocks, (path, offset, size, address)
            blocks[address] = data[offset + 32:offset + 32 + size]
    assert blocks, path
    return blocks

if not __debug__:
    raise SystemExit("Enable Python assertions")
import re
blocks = firmware_blocks(sys.argv[1])
data = b"".join(blocks[a] for a in sorted(blocks))
rev = re.search(rb"render ([0-9a-f]{8}) LVGL ", data)
assert rev and b"edgetx-tx16smk3-" in data and b"Rebooting into UF2" in data
print(rev[1].decode())
