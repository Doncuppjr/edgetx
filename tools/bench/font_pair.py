"""Capture paired GX12 font measurements or replay them without hardware."""
import argparse
import csv
from pathlib import Path
from statistics import median
import time

GROUPS = {"JPA": (0, 1, 2, 3, 4), "CNA": (0, 4), "CNB": (1, 2, 3),
          "TWA": (0, 4), "TWB": (1, 2, 3)}
FONTS = ("bold_STD", "XXS", "XS", "L", "bold_XL")
MODES = (["idle"] + ["lz4", "run", "run", "lz4"] * 2 + ["idle"] +
         ["run", "lz4", "lz4", "run"] * 3 + ["idle"])
FIELDS = "group index mode samples sum_us min_us max_us work_us peak_us blocks".split()


def parse(tag, index, text):
    lines = [s.split() for s in text.splitlines() if s.startswith(("M ", "D "))]
    if not lines or lines[0][:2] != ["M", tag] or len(lines[0]) != 12:
        raise ValueError(f"{tag} window {index}: wrong image or incomplete mixer record")
    n, total, low, high, _, _, work, peak, _, _ = map(int, lines[0][2:])
    if n < 2 or not low * (n - 1) <= total <= high * (n - 1):
        raise ValueError("Invalid mixer intervals")
    mode = MODES[index]
    ids = () if mode == "idle" else GROUPS[tag]
    blocks = []
    for line in lines[1:]:
        if line[0] != "D" or len(line) != 6:
            raise ValueError("Invalid font record")
        i, size, wall, cpu, extra = map(int, line[1:])
        if min(size, wall) <= 0 or min(cpu, extra) < 0:
            raise ValueError("Invalid timing")
        blocks.append((i, size, wall, cpu, extra))
    if tuple(b[0] for b in blocks) != ids:
        raise ValueError(f"{tag} window {index}: missing or unexpected block")
    return [tag, index, mode, n, total, low, high, work, peak,
            ";".join(" ".join(map(str, b)) for b in blocks)]


def capture(port, tag, dest):
    import serial
    from run import command
    dest.mkdir(exist_ok=True, parents=True)
    with serial.Serial(port, 115200, timeout=.15, write_timeout=2, exclusive=True) as s:
        status = command(s, "set bench")
        if "ETXBIN1 board=gx12 " not in status or "usb_serial=1 vcp_cli=1" not in status:
            raise ValueError(status)
        result = command(s, "fonts check")
        if f"PASS {tag} 168000000" not in result.splitlines():
            raise ValueError(result)
        print(status, result)
        with (dest / (tag + ".csv")).open("x", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(FIELDS)
            for index, mode in enumerate(MODES):
                record = parse(tag, index, command(s, "fonts " + mode))
                writer.writerow(record)
                f.flush()
                print(tag, index, mode, flush=True)
                time.sleep(.15)


def report(folder):
    timings, gaps, sizes = {}, {}, {}
    for tag in GROUPS:
        with (folder / (tag + ".csv")).open(newline="") as f:
            reader = csv.DictReader(f)
            if reader.fieldnames != FIELDS:
                raise ValueError(tag)
            rows = list(reader)
        if len(rows) != len(MODES):
            raise ValueError(f"Incomplete {tag}")
        for index, row in enumerate(rows):
            mode = MODES[index]
            if (row["group"], row["index"], row["mode"]) != (tag, str(index), mode):
                raise ValueError(f"Unexpected order in {tag}")
            m = "M {} {} {} {} {} 0 0 {} {}".format(
                tag, row["samples"], row["sum_us"], row["min_us"], row["max_us"],
                row["work_us"], row["peak_us"])
            blocks = row["blocks"].split(";") if row["blocks"] else []
            parse(tag, index, m + " 0 0" + "".join("\nD " + b for b in blocks))
            gaps.setdefault(mode, []).append((int(row["samples"]) - 1, int(row["sum_us"]),
                                              int(row["min_us"]), int(row["max_us"])))
            for block in blocks:
                i, size, wall, _, _ = map(int, block.split())
                key = (tag[:2], i)
                if sizes.setdefault(key, size) != size:
                    raise ValueError("Decoded size changed")
                timings.setdefault((tag[:2], mode, index), {})[i] = wall
    for lang in ("CN", "TW", "JP"):
        for i, name in enumerate(FONTS + ("Total",)):
            values = []
            for mode in ("lz4", "run"):
                runs = [timings[lang, mode, j] for j, op in enumerate(MODES) if op == mode]
                values.append(median(sum(r.values()) if i == 5 else r[i] for r in runs) / 1000)
            yield f"{lang} {name} LZ4 {values[0]:.4f} DEFLATE {values[1]:.4f} added {values[1]-values[0]:.4f} ms"
    for mode, records in gaps.items():
        n, total, low, high = zip(*records)
        yield f"{mode} mixer {sum(n)} intervals min/mean/max {min(low)}/{sum(total)/sum(n):.4f}/{max(high)} us"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--capture", choices=GROUPS)
    parser.add_argument("--port")
    args = parser.parse_args()
    if bool(args.capture) != bool(args.port):
        parser.error("--capture and --port must be used together")
    if args.capture:
        capture(args.port, args.capture, args.directory)
    else:
        print(*report(args.directory), sep="\n")
