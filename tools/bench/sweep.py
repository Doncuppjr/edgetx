"""Capture or replay the Mk3 1 ms rendering sweep on an ELRS probe build."""
import argparse
import csv
from pathlib import Path
import re
import statistics
import time

from run import command, profile


def measure(tag, data, screen):
    def numbers(prefix):
        line = next(line for line in data.splitlines() if line.startswith(prefix + " "))
        return list(map(int, line.split()[1:]))

    mode, count, hz, intervals, low, high, _ = numbers("RP")
    total, = numbers("INTERVAL_SUM")
    bins = [numbers(f"G {i}")[1] for i in range(10)]
    rows = []
    for line in data.splitlines():
        if not line.startswith("D "):
            continue
        i, j, *values = map(int, line.split()[1:])
        if not j:
            rows.append([])
        if i != len(rows) - 1 or j != len(rows[i]):
            raise ValueError(f"{tag}: incomplete trace")
        rows[i].extend(values)
    if (len(rows) != count or not rows or sum(bins) != intervals or
            not intervals or abs(total / intervals - 1000) >= 1 or
            "Bench period 1000 us" not in data or
            any(len(r) != 100 or r[38] != screen for r in rows)):
        raise ValueError(f"{tag}: check screen, trace and mixer period")
    elapsed = rows[-1][0] + rows[-1][1] * 1e6 / hz
    paint = [r[16] for r in rows if r[29]]
    return dict(test=tag, mode=mode, frames=len(paint),
                fps=round(len(paint) * 1e6 / elapsed, 3),
                paint_ms=statistics.median(paint) / 1000 if paint else None,
                intervals=intervals, mean_us=round(total / intervals, 4),
                min_us=low, max_us=high, within10_pct=round(100 * bins[3] / intervals, 3))


def sweep(out, port=None):
    def query(name):
        reply = command(port, "probe " + name)
        with (out / "status.log").open("a") as log:
            log.write(reply + "\n")
        return reply

    def test(name, tag, screen):
        path = out / (name + ".txt")
        if port is not None:
            path.write_text(profile(port, tag))
        result = measure(name, path.read_text(), screen)
        print(result, flush=True)
        if port is not None:
            time.sleep(1)
        return result

    if port is not None:
        if ("model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0" not in command(port, "set bench")
                or " LVGL " not in query("version") or "Mixer period 1000 us" not in query("period")
                or "active=0" not in query("elrs")):
            raise RuntimeError("Check model, probe build, ELRS and period")
    results = [test(str(i), f"{i}d1k", screen)
               for i, screen in enumerate([1, 1, 1, 1, 1, 2, 2, 3, 3])]
    try:
        if port is not None:
            query("elrsreset")
            query("elrsopen")
            time.sleep(8)
            if not re.search(r"active=1 .*errors=0 ", query("elrs")):
                raise RuntimeError("Check ELRS tool")
        results.append(test("elrs", "0d1k", 4))
        if port is not None and not re.search(r"active=1 .*errors=0 ", query("elrs")):
            raise RuntimeError("ELRS did not complete cleanly")
    finally:
        if port is not None:
            query("elrsclose")
            time.sleep(2)
            if "active=0" not in query("elrs"):
                raise RuntimeError("Check ELRS exit")
    results.append(test("1repeat", "1d1k", 1))
    for i, key in enumerate("moom", 8):
        try:
            results.append(test(f"8{key}1k-{i}", f"8{key}1k", 3))
        finally:
            if port is not None:
                query("elrslive")
    if port is not None:
        query("period")
    with (out / "sweep.csv").open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=results[0])
        writer.writeheader()
        writer.writerows(results)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--port", help="Omit to replay existing traces")
    args = parser.parse_args()
    if args.port:
        import serial
        args.directory.mkdir(parents=True, exist_ok=False)
        with serial.Serial(args.port, 115200, timeout=.15, write_timeout=1, exclusive=True) as link:
            sweep(args.directory, link)
    else:
        sweep(args.directory)
