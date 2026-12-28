import unittest
from pathlib import Path
from font_pair import parse, report


class FontPairTests(unittest.TestCase):
    def test_reference(self):
        lines = list(report(Path(__file__).with_name("font-results")))
        self.assertEqual(len(lines), 21)
        for lang, delta in (("CN", "904.4090"), ("TW", "997.7445"), ("JP", "482.0410")):
            self.assertTrue(any(line.startswith(lang + " Total ") and delta in line for line in lines))

    def test_fast_decoder(self):
        lines = list(report(Path(__file__).with_name("font-results-fast")))
        for lang, extra in (("CN", "407.4460"), ("TW", "439.0595"), ("JP", "218.6865")):
            self.assertTrue(any(line.startswith(lang + " Total ") and
                                line.endswith("added " + extra + " ms") for line in lines))

    def test_missing_font(self):
        with self.assertRaises(ValueError):
            parse("CNA", 1, "M CNA 2 4000 4000 4000 1 1 1 1 0 0\nD 0 92338 5000 4500 0")

    def test_wrong_group(self):
        with self.assertRaises(ValueError):
            parse("TWA", 0, "M CNA 2 4000 4000 4000 1 1 1 1 0 0")
