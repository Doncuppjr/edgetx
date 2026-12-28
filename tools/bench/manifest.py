"""Inspect an already built ARM bench image without touching USB."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


def require(ok, message):
    if not ok:
        raise ValueError(message)


def inspect_build(out, revision, expected=None):
    arm = out / "arm-none-eabi"
    cache = dict(re.findall(r"^([A-Za-z0-9_]+):[^=\n]+=([^\n]*)$",
                            (arm / "CMakeCache.txt").read_text(), re.M))
    image = arm / "firmware.bin"
    data = image.read_bytes()
    profile = cache.get("ETX_DIAGNOSTICS", "").upper()
    board = cache["PCB"]
    mono = board == "X7"
    require(board in ("TX15", "TX16SMK3") or (mono and cache.get("PCBREV") == "GX12"),
            "Unsupported bench board")
    require(profile, "No diagnostics selector in this build")
    if profile == "ON":
        profile = "MONO" if mono else "FRAME"
    stem = {"X7": "gx12", "TX16SMK3": "mk3", "TX15": "tx15"}[board]
    target = "gx12" if mono else board.lower()
    require(f"edgetx-{target}-".encode() in data, "Firmware board mismatch")
    short = revision[:8]
    require(f"({short})".encode() in data, "Firmware revision mismatch")
    require(b"usb_serial=%d vcp_cli=%d" in data, "Missing USB CLI settings")
    if mono:
        markers = [f"ETXBIN1 board=gx12 rev={short}".encode(), b"binfo", b"bput",
                   b"check CRC", b"bin CRC"]
        require(profile in ("MONO", "FONT", "TILES", "OFF"), "Wrong mono mode")
        require((b"start|diff|read" in data) == (profile != "OFF"), "Mono probe mismatch")
        require((b"check|run|idle" in data) == (profile == "FONT"), "Font probe mismatch")
        suffix = {"MONO": "", "FONT": "-" + cache.get("F4_FONT_LANGUAGE", ""),
                  "TILES": "-tiles", "OFF": "-off"}[profile]
        if profile == "FONT":
            tag = cache["F4_FONT_LANGUAGE"]
            require((tag + "\0").encode() in data, "Font group mismatch")
        if profile == "TILES":
            require(b"tiles\0" in data, "Missing tiles")
        name = stem + suffix
    else:
        markers = [b"Rebooting into UF2", b"Bench settings:"]
        version = 9 if cache.get("ETX_LV96_" + stem.upper()) == "ON" else 8
        require((b"probe 0 idle" in data) == (profile != "OFF"), "Color probe mismatch")
        mode = "dma" if profile == "DETAIL" and cache.get("LVGL_DMA2D") == "ON" else profile.lower()
        name = f"{stem}-{version}-{mode}"
    require(all(token in data for token in markers), "Missing unattended update support")
    require(not expected or name == expected, f"Expected {expected}, found {name}")
    paths = [image] if mono else [image, arm / "firmware.uf2"]
    files = {p.name: {"bytes": p.stat().st_size,
                      "sha256": hashlib.sha256(p.read_bytes()).hexdigest()} for p in paths}
    commands = ["set bench"]
    if profile != "OFF":
        commands += ["binfo 4096"] if mono else ["probe version", "probe period"]
    if profile == "FONT":
        commands.append("fonts check")
    return dict(schema=1, profile=name, diagnostics=profile, revision=revision,
                board=cache["PCBREV"] if mono else board, transport="BIN" if mono else "UF2",
                files=files, checks=commands)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--expect")
    args = parser.parse_args()
    rev = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=Path(__file__).parent,
                                  text=True).strip()
    try:
        print(json.dumps(inspect_build(args.out, rev, args.expect), indent=2))
    except (ValueError, KeyError, OSError) as error:
        parser.error(str(error))
