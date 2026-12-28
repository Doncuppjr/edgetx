"""Configure-only checks. No radio, toolchain or source checkout changes."""
import subprocess
import tempfile
import unittest
from pathlib import Path

SELECTOR = Path(__file__).resolve().parents[2] / "radio/src/diagnostics.cmake"


class Diagnostics(unittest.TestCase):
    def select(self, target="GX12", valid=True, **flags):
        args = dict(CLI="ON", USB_SERIAL="ON", LUA="ON")
        if target == "GX12":
            args.update(PCB="X7", BENCH_NATIVE_BIN="ON", CPU_TYPE_FULL="STM32F407xG",
                        LCD_DRIVER="lcd_driver_spi.cpp")
        elif target == "TX15":
            args.update(PCB=target, BENCH_TX15_UF2="ON")
        else:
            args.update(PCB=target, UART4_POSE_AUDIO_BENCH="ON")
        args.update(flags)
        with tempfile.TemporaryDirectory() as folder:
            script = Path(folder) / "test.cmake"
            script.write_text(f'cmake_minimum_required(VERSION 3.21)\ninclude("{SELECTOR.as_posix()}")\n' + """
if(COMMAND etx_configure_probes)
  etx_configure_probes()
endif()
foreach(flag LIVE_RENDER_PROBE MONO_RENDER_PROBE RENDER_COMPARE RENDER_COMPONENTS
             RENDER_PIPELINE RENDER_FAST_SW ELRS_TOOL_PROBE F4_FONT_LANGUAGE F4_TILE_ARCHIVE)
  if(${flag})
    message("enabled=${flag}")
  endif()
endforeach()
""")
            result = subprocess.run(["cmake", *(f"-D{k}={v}" for k, v in args.items()),
                                     "-P", script], text=True, capture_output=True)
            self.assertEqual(result.returncode == 0, valid, result.stderr)
            return {x[8:] for x in result.stderr.splitlines() if x.startswith("enabled=")}

    def test_off_and_legacy(self):
        self.assertFalse(self.select())
        self.assertFalse(self.select(ETX_DIAGNOSTICS="OFF", MONO_RENDER_PROBE="ON",
                                     LIVE_RENDER_PROBE="ON", RENDER_PIPELINE="ON"))
        self.assertEqual(self.select(MONO_RENDER_PROBE="ON"), {"MONO_RENDER_PROBE"})

    def test_color(self):
        base = {"LIVE_RENDER_PROBE", "RENDER_COMPARE"}
        for board in ("TX15", "TX16SMK3"):
            self.assertEqual(self.select(board, ETX_DIAGNOSTICS="ON"), base)
            self.assertEqual(self.select(board, ETX_DIAGNOSTICS="PAINT"), base | {"RENDER_COMPONENTS"})
            self.assertEqual(self.select(board, ETX_DIAGNOSTICS="ELRS", ETX_RADIO_LV96="ON"),
                             base | {"ELRS_TOOL_PROBE", "RENDER_PIPELINE", "RENDER_FAST_SW"})

    def test_mono(self):
        for mode, payload in (("MONO", set()), ("FONT", {"F4_FONT_LANGUAGE"}),
                              ("TILES", {"F4_TILE_ARCHIVE"})):
            self.assertEqual(self.select(ETX_DIAGNOSTICS=mode, F4_FONT_LANGUAGE="JPA",
                                         F4_TILE_ARCHIVE=__file__), payload | {"MONO_RENDER_PROBE"})

    def test_incompatible(self):
        for override in (dict(CPU_TYPE_FULL="STM32F407xE"), dict(LCD_DRIVER="other"),
                         dict(CLI="OFF"), dict(USB_SERIAL="OFF"), dict(BENCH_NATIVE_BIN="OFF")):
            self.select(valid=False, ETX_DIAGNOSTICS="MONO", **override)
        for mode in ("typo", "FRAME", "FONT", "TILES"):
            self.select(valid=False, ETX_DIAGNOSTICS=mode)
        self.select("TX15", valid=False, ETX_DIAGNOSTICS="ELRS", LUA="OFF")
        self.select("TX16SMK3", valid=False, ETX_DIAGNOSTICS="FRAME", UART4_POSE_AUDIO_BENCH="OFF")


class Manifest(unittest.TestCase):
    def test_image_identity_and_probe_marker(self):
        from manifest import inspect_build
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            arm = out / "arm-none-eabi"
            arm.mkdir()
            cache = arm / "CMakeCache.txt"
            cache.write_text("PCB:STRING=X7\nPCBREV:STRING=GX12\nETX_DIAGNOSTICS:STRING=OFF\n")
            revision = "a" * 40
            image = arm / "firmware.bin"
            content = (b"edgetx-gx12-test (aaaaaaaa) ETXBIN1 board=gx12 rev=aaaaaaaa "
                       b"usb_serial=%d vcp_cli=%d binfo bput check CRC bin CRC")
            image.write_bytes(content)
            result = inspect_build(out, revision, "gx12-off")
            self.assertEqual(result["transport"], "BIN")
            self.assertEqual(result["files"]["firmware.bin"]["bytes"], len(content))
            with self.assertRaisesRegex(ValueError, "revision"):
                inspect_build(out, "b" * 40)
            with self.assertRaisesRegex(ValueError, "Expected"):
                inspect_build(out, revision, "gx12")
            image.write_bytes(content + b"start|diff|read")
            with self.assertRaisesRegex(ValueError, "probe mismatch"):
                inspect_build(out, revision)
            image.write_bytes(content.replace(b"bput", b"xxxx"))
            with self.assertRaisesRegex(ValueError, "update support"):
                inspect_build(out, revision)
