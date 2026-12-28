"""Measure standalone Lua canvas costs or replay saved Mk3 traces."""
import argparse
import csv
from pathlib import Path
import re
import statistics
import sys
import time

from run import command, profile

BASE = ("0d", "0x", "0d")
OPT = ("0s", "0b", "0u", "0d", "0k", "0x", "0d")


def capture(port, directory, optimized):
    import serial

    directory.mkdir(parents=True)
    with serial.Serial(port, 115200, timeout=.15, write_timeout=1, exclusive=True) as s, \
            (directory / "trace.log").open("w") as log:
        def query(cmd, expected):
            reply = command(s, cmd)
            print(reply, file=log, flush=True)
            if expected not in reply:
                raise ValueError(reply)
            return reply

        query("set bench", "model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0")
        query("probe version", " LVGL 9.6." if optimized else " LVGL ")
        query("probe period", "Mixer period")
        query("probe elrs", "ELRS active=0")
        query("probe elrsreset", "ELRS active=0")
        try:
            query("probe elrsopen", "ELRS active=1")
            time.sleep(8)
            for i, tag in enumerate(OPT if optimized else BASE):
                state = query("probe elrs", "ELRS active=1")
                if not all(x in state for x in ("errors=0 ", "lvgl=0 ", "blocked=0 ")):
                    raise ValueError(state)
                path = directory / f"{i}{tag}.txt"
                path.write_text(profile(s, tag))
                print(path, flush=True)
                frame_summary(path)
        finally:
            query("probe elrsclose", "ELRS active=")
            time.sleep(2)
            query("probe elrs", "ELRS active=0")
            query("probe period", "Mixer period")


def frame_summary(path):
    text = path.read_text()
    def numbers(key):
        match = re.search("^" + key + r" (.+)$", text, re.M)
        if not match:
            raise ValueError(f"{path}: missing {key}")
        return list(map(int, match[1].split()))

    mode, n, _, count, low, high, _ = numbers("RP")
    total, = numbers("INTERVAL_SUM")
    gaps = [numbers(f"G {i}")[0] for i in range(10)]
    if mode or not n or not total or not count or sum(gaps) != count:
        raise ValueError(f"{path}: invalid mixer or mode data")
    rows = []
    for line in text.splitlines():
        if line.startswith("D "):
            i, j, *values = map(int, line.split()[1:])
            if j == 0:
                rows.append([])
            if i != len(rows) - 1 or j != len(rows[-1]) or len(values) != 10:
                raise ValueError(f"{path}: incomplete frame")
            rows[-1].extend(values)
    if len(rows) != n or any(len(r) != 100 or r[38] != 4 for r in rows):
        raise ValueError(f"{path}: missing rows or unexpected screen")
    checked, bad = (sum(r[i] for r in rows) for i in (66, 67))
    if path.stem.endswith("0k") and (not checked or bad):
        raise ValueError(f"{path}: {checked} pixels checked, {bad} mismatches")

    def ms(i):
        return round(statistics.mean(r[i] for r in rows) / 1000, 3)

    return [path, n, round(n * 1e6 / total, 3), ms(2), ms(42), ms(16), ms(14),
            checked, bad, count, round(total / count, 3), low, high,
            round(100 * gaps[3] / count, 1), sum(gaps[7:])]


def callbacks(path):
    text = path.read_text()
    pairs = re.findall(r"([\d.]+) probe elrs(open|exit)\nELRS active=1 runs=(\d+)", text)
    if [p[1] for p in pairs] != ["open", "exit"] * 2 or "ELRS active=0" not in text:
        raise ValueError(f"{path}: expected two navigation cycles")
    crc = set(re.findall(r"FILE bytecode=\d bytes=[1-9]\d* crc=([0-9a-f]+)", text))
    if len(crc) != 1 or re.search(r"(?:errors|blocked)=[1-9]", text):
        raise ValueError(f"{path}: check Lua errors, CRC and blocked writes")
    for i in (0, 2):
        seconds = float(pairs[i+1][0]) - float(pairs[i][0])
        runs = int(pairs[i+1][2]) - int(pairs[i][2])
        if seconds <= 0 or runs <= 0:
            raise ValueError(f"{path}: invalid counters")
        yield [path, i // 2 + 1, next(iter(crc)), round(seconds, 3), runs,
               round(runs / seconds, 3)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    cap = sub.add_parser("capture")
    cap.add_argument("port")
    cap.add_argument("directory", type=Path)
    cap.add_argument("--optimized", action="store_true")
    for name in ("frames", "callbacks"):
        sub.add_parser(name).add_argument("paths", type=Path, nargs="+")
    args = parser.parse_args()
    if args.action == "capture":
        capture(args.port, args.directory, args.optimized)
        return
    out = csv.writer(sys.stdout)
    if args.action == "callbacks":
        out.writerow("log cycle crc seconds runs callbacks_per_second".split())
        for path in args.paths:
            out.writerows(callbacks(path))
    else:
        out.writerow(("path loops loops_per_second task_ms events_ms paint_ms sync_ms "
                      "checked_pixels bad_pixels intervals mean_us min_us max_us "
                      "percent_990_1010 over1250").split())
        for directory in args.paths:
            files = sorted(directory.glob("[0-9]0?.txt"))
            if not files:
                raise ValueError(f"{directory}: no Lua frame dumps")
            for path in files:
                out.writerow(frame_summary(path))


if __name__ == "__main__":
    main()
