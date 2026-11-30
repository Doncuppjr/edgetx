# EdgeTX GPS v0.1.0

[Download the TX15 firmware and Lua app](EdgeTX-GPS-v0.1.0-TX15.zip) · [SHA-256](SHA256SUMS) · [Color preview](EdgeTX-GPS-preview.jpg)

EdgeTX GPS adds a satellite list, C/N0 signal bars, a sky plot, and receiver settings.
On color displays, tap the tabs, swipe the lists, and tap a sky marker to inspect
a satellite. The dial and PAGE controls also work. The app includes a compact
monochrome view and navigation CSV logging.

## Install

1. On a RadioMaster TX15, flash TX15-GPS-v0.1.0.uf2 using the EdgeTX bootloader.
   A TX15 already running the compatible GPS firmware from de690f30 can use the
   Lua update directly.
2. Copy SCRIPTS/TOOLS/EdgeTX GPS.lua from the archive to the same path on the SD
   card. If present, remove the older EdgeTX GPS.luac cache or the obsolete TX15
   GPS.lua and TX15 GPS.luac tool files.
3. Open **SYS → Tools → EdgeTX GPS**.

Satellite views and settings require the GPS Lua bindings provided by the
included TX15 firmware. Overview and CSV logging can also use an EdgeTX build
that provides getTxGPS(). The included UF2 targets the TX15.

## Verified

The TX15 firmware build is de690f30. It was flashed and verified by readback.
The radio restored its saved constellation, 10 Hz, and 230400-baud settings
on boot and received fresh NAV-SAT reports. Automatic timeout recovery to
115200 was covered by a controlled test of the firmware.

The Lua app is from 7aca61d1. Its touchscreen tabs, satellite scrolling, sky
marker selection, and Settings edit and cancel controls were checked on the
TX15. Host tests covered five color sizes and two monochrome sizes.
