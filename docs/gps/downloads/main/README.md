# EdgeTX GPS for TX15 on main

This bundle contains TX15 firmware built from fork main commit
`9c0df4c5f` and the matching EdgeTX GPS Lua app.

1. Back up the radio models and settings.
2. Flash `TX15-EdgeTX-GPS-main.uf2` using the TX15 EdgeTX bootloader.
3. Copy `SCRIPTS/TOOLS/EdgeTX GPS.lua` from the archive to the same path on
   the radio SD card. Remove stale `EdgeTX GPS.luac` or older
   `TX15 GPS.lua` and `TX15 GPS.luac` files if present.
4. Open **SYS → Tools → EdgeTX GPS**.

The TX15 build uses Bluetooth, internal GPS, and the serial CLI. The same Lua
app was exercised on the TX15 touchscreen. The main firmware was compiled
and checked with recorded receiver data and simulated receiver settings.

[Download the firmware and Lua app](EdgeTX-GPS-TX15-main.zip) · [SHA-256](SHA256SUMS) · [GPS app guide](../../README.md)
