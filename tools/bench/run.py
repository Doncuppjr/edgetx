"""Capture serial diagnostics. Never writes firmware or changes USB settings."""
import argparse
import os
from pathlib import Path
import re
import time


def command(s, request):
    s.reset_input_buffer()
    s.write((request + "\n").encode())
    deadline = time.monotonic() + 45
    data = bytearray()
    while time.monotonic() < deadline:
        data.extend(s.read(4096))
        if data.endswith(b"\n> "):
            return data.decode(errors="replace").replace("\r", "")
    raise TimeoutError(request)


def profile(s, tag):
    rows = {}
    for i in range(5):
        data = command(s, "probe " + (tag if not i else tag[0] + "r"))
        if not i:
            header = data.split("\nD ")[0]
            match = re.search(r"^RP \d (\d+) ", data, re.M)
            if not match or not 0 < int(match[1]) <= 300:
                raise ValueError(data[:300])
            count = int(match[1])
            if len(tag) == 4 and tag.endswith("1k") and "Bench period 1000 us" not in header:
                raise ValueError("1 ms override unavailable")
        for line in data.splitlines():
            if re.fullmatch(r"D( \d+){12}", line.strip()):
                a, b = map(int, line.split()[1:3])
                if a < count and b < 100 and b % 10 == 0:
                    rows[a, b] = line
        if len(rows) == 10 * count:
            return header + "\n" + "\n".join(rows[k] for k in sorted(rows)) + "\nENDRP\n"
    raise ValueError("Incomplete frame dump")


def gx(s, test):
    if test in ("idle", "run"):
        check = command(s, "fonts check")
        if "PASS " not in check:
            raise ValueError(check)
        data = command(s, "fonts " + test)
        if "\nM " not in data or data.count("\nD ") != (5 if test == "run" else 0):
            raise ValueError(data[:300])
        return check + data
    if "ARMED" not in command(s, "mono " + test):
        raise ValueError("Not armed")
    time.sleep(6.8)
    for _ in range(15):
        data = command(s, "mono read")
        if "BUSY" not in data:
            key = "T" if test == "tiles" else "F"
            if "\nM " not in data or data.count("\n" + key + " ") != 128:
                raise ValueError("Incomplete GX12 dump")
            return data
        time.sleep(1)
    raise TimeoutError(test)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("port")
    p.add_argument("output", type=Path)
    p.add_argument("tests", nargs="+")
    a = p.parse_args()
    mk3 = all(re.fullmatch(r"[0-8](?:[dqyxubksvcfpwtnjl](?:1k)?)?", t) for t in a.tests)
    if not mk3 and not set(a.tests) <= {"start", "diff", "tiles", "idle", "run"}:
        p.error("Use only Mk3 modes or only GX12 tests")
    import serial
    a.output.mkdir(parents=True, exist_ok=False)
    os.chdir(a.output)
    with serial.Serial(a.port, 115200, timeout=.15, write_timeout=1, exclusive=True) as s:
        status = command(s, "set bench")
        if "model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0" not in status:
            raise ValueError(status)
        if mk3:
            status += command(s, "probe version") + command(s, "probe period")
            if " LVGL " not in status:
                raise ValueError(status)
        elif "board=gx12" not in status:
            raise ValueError(status)
        Path("status.log").write_text(status)
        print(status)
        for i, t in enumerate(a.tests):
            data = profile(s, t) if mk3 else gx(s, t)
            Path(f"{t}-{i:02}.txt").write_text(data)
            print(t, len(data), "bytes", flush=True)
            time.sleep(1)
        if mk3:
            Path("end.log").write_text(command(s, "probe period"))


if __name__ == "__main__":
    main()
