"""Compare the firmware inflater with the original LZ4 assets on a host."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import lz4.block

root = Path(__file__).resolve().parents[2] / "radio/src"
port = root / "gui/colorlcd/lv96"
sys.path.insert(0, str(port))
from pack_font import repack


def payload(source):
    block = source.split("lz4FontData[]", 1)[1].split("};", 1)[0]
    return bytes.fromhex("".join(re.findall(r"0x([0-9a-fA-F]{2})", block)))


def field(source, name):
    return int(re.search(r"\." + name + r"\s*=\s*(\d+)", source)[1])


def check(path, decoder):
    source = path.read_text()
    size = field(source, "uncomp_size")
    prefix = field(source, "glyph_bitmap")
    expected = lz4.block.decompress(payload(source), uncompressed_size=size)
    for enable in (False, True):
        packed = repack(source, enable)
        data = payload(packed)
        if packed == source:
            continue
        if field(packed, "deflated"):
            data = subprocess.run([decoder, str(size)], input=data,
                                  stdout=subprocess.PIPE, check=True).stdout
        else:
            data = lz4.block.decompress(data, uncompressed_size=size)
        result = bytearray(data)
        for i in range(8, prefix):
            result[i] = (result[i] + result[i - 8]) & 255
        if result != expected:
            raise ValueError(path)
    print("PASS", path.name)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        decoder = Path(folder) / "decode"
        subprocess.run(["c++", "-std=c++17", "-O2", "-I", port,
                        Path(__file__).with_name("decode.cpp"), "-o", decoder], check=True)
        for language in ("cn", "tw", "jp"):
            for font in ("bold_STD", "XXS", "XS", "L", "bold_XL"):
                check(root / f"fonts/lvgl/std/lv_font_{language}_{font}.c", decoder)
