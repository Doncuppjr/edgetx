"""Offline regression checks for the Lua rendering bench."""
import tempfile
import unittest
from pathlib import Path

from lua_rate import callbacks, frame_summary


class TestLuaRate(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "40k.txt"

    def dump(self, checked=384000, bad=0):
        row = [0] * 100
        row[38], row[66], row[67] = 4, checked, bad
        lines = ["RP 0 1 480000000 80 980 1020 0", "INTERVAL_SUM 80000"]
        lines.extend(f"G {i} {80 if i == 3 else 0}" for i in range(10))
        for j in range(0, 100, 10):
            lines.append(f"D 0 {j} " + " ".join(map(str, row[j:j+10])))
        self.path.write_text("\n".join(lines))

    def test_frame_and_mixer_rates(self):
        self.dump()
        row = frame_summary(self.path)
        self.assertEqual(row[2], 12.5)
        self.assertEqual(row[10], 1000)
        self.assertEqual(row[13], 100)

    def test_missing_or_different_pixels(self):
        for checked, bad in [(0, 0), (384000, 1)]:
            self.dump(checked, bad)
            with self.assertRaises(ValueError):
                frame_summary(self.path)

    def test_missing_frame_chunk(self):
        self.dump()
        self.path.write_text(self.path.read_text().split("D 0 90 ")[0])
        with self.assertRaises(ValueError):
            frame_summary(self.path)

    def test_callback_deltas(self):
        lines = ["ELRS active=0", "FILE bytecode=1 bytes=10 crc=12345678"]
        for sec, op, runs in [(1, "open", 0), (3, "exit", 25),
                              (8, "open", 30), (9, "exit", 45)]:
            lines.append(f"{sec} probe elrs{op}\nELRS active=1 runs={runs}")
        self.path.write_text("\n".join(lines))
        self.assertEqual([r[-1] for r in callbacks(self.path)], [12.5, 15])
        self.path.write_text(self.path.read_text() + "\nerrors=1")
        with self.assertRaises(ValueError):
            list(callbacks(self.path))


if __name__ == "__main__":
    unittest.main()
