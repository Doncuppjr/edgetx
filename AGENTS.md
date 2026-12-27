# EdgeTX bench development

## Unattended build and flash

- Use rtx3090 as the default EdgeTX build host when the exact branch,
  source commit and toolchain are staged. Keep a warm build tree. Use
  AiPal for USB access, artifact verification, flashing and bench checks.
- On rtx3090 the Mk3 checkout is `~/tx15-bridge/edgetx-mk3-codec`.
  `bash ~/tx15-bridge/mk3-codec-bench/build-mk3.sh` publishes the UF2,
  source commit and SHA-256 manifest under an immutable release ID.
  On AiPal use `bash ~/tx15-bridge/mk3-codec-bench/pull-and-flash-mk3.sh RELEASE`
  with that exact ID. Verify the intended branch, commit and digest.
- Preserve the Mk3 remote lifecycle. From USB CLI send `reboot uf2`,
  identify the loader by serial and Board-ID, write and flush the verified
  image, then wait for firmware and USB CLI to return. Validate with a
  real CLI command and feature checks. The standalone updater on AiPal
  is `~/tx15-bridge/mk3-codec-bench/flash-mk3-lifecycle.sh`.
- Mk3 bench models use saved USB Serial with VCP CLI. Check the active model
  before `set bench apply`, which also disables its throttle warning.
  Keep that setting scoped to the selected bench model. Verify an ordinary
  reboot as well as an unattended UF2 cycle. Use physical recovery only
  after diagnosing the USB or startup failure.

## GX12 unattended USB/BIN updates

Preserve the native USB/BIN loop in every GX12 test build, including debug,
profiling and release tests. Keep the Mk3 UF2 loop intact. Never send
`reboot dfu` or `reboot uf2` to the GX12. ROM DFU left this radio offline.
Keep the installed loader and physical trim-button recovery available.

1. On rtx3090 verify the intended source in `~/tx15-bridge/edgetx-mk3-codec`
   includes the native changes from `codex/f407-native-bin` at `17521cef`
   or their equivalent. Use `PCB=X7 PCBREV=GX12 BENCH_NATIVE_BIN=ON CLI=ON
   USB_SERIAL=ON LUA=ON` for bench images. Keep the bench option default-off
   for normal distribution. The Release helper is
   `bash ~/tx15-bridge/lvbench/bin.sh X7:GX12`. Require a fresh
   `PASS X7:GX12` and verify the embedded revision against the intended commit.
   Keep the warm tree. Git ref changes refresh the ARM stamp, and bin.sh
   checks HEAD, stamp.h and the embedded GX12 CLI revision before PASS.
   A failed build can leave an old BIN on disk. Never deploy it.
   Take `~/tx15-bridge/lvbench/binboards/X7:GX12/arm-none-eabi/firmware.bin`,
   record the full commit and SHA-256, and transfer that exact full BIN and
   manifest to AiPal. Reject images missing ETXBIN1, bput, binfo, set bench,
   reboot check or reboot bin support.
2. On AiPal use `cd ~/tx15-bridge/mk3-codec-bench/gx12`. Verify the manifest
   and set `BIN` to the full image path and `SHA256` to its published digest.
   Run `python3 native.py status "$BIN" "$SHA256"`. Check GX12 serial
   `00000000001B`, loader CRC `45b132c7` and `set bench` reporting
   `model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0`. Keep the warning
   change confined to this bench model. Stop on mismatches. The wrapper
   `run-native.sh` is pinned to GX12-1752.bin. Its update mode reflashes
   that baseline. Use native.py with the new artifact for future tests.
3. Run `python3 native.py update "$BIN" "$SHA256"`. The updater skips the
   first 32 KiB, pads the application to 4096-byte blocks and uses bput to
   stage `/FIRMWARE/BENCH.UPD`. It automatically runs the read-only
   `reboot check` CRC pass (result 2, application unchanged) before
   `reboot bin`. Require USB CLI to return after both resets. Verify result 3,
   unchanged loader CRC, matching application CRC and target revision,
   `ls /FIRMWARE` and feature-specific checks. After any loader or USB settings
   change also run `python3 native.py reboot "$BIN" "$SHA256"` to verify the
   saved USB default. Leave the latest working build running.
4. On failure inspect USB enumeration, CLI, CRCs and storage before retrying.
   Result 1 means preflight failed and 4 indicates incomplete programming.
   For bootstrap or recovery only, use the matching full GX12 BIN with
   Write Firmware in the trim loader. If the native loader also needs
   installation, use Flash Bootloader on that BIN in the running radio's
   SD browser with stable power. Reverify installed CRCs, ordinary reboot
   and an unattended cycle. Never overwrite the loader in a routine update.

## Hardware coverage and review

- Enumerate eligible targets from board and port definitions. Gate on
  peripheral direction, pin routing, power/enable signals, DMA and baud
  capabilities. Keep hardware mappings in the target definition and share
  the implementation. Build all eligible targets and a representative
  feature-disabled or ineligible build. State which targets were built and
  which were tested on hardware.
- GPS and RIO use shared receiver APIs. Verify the full path on supported
  onboard and AUX configurations, including NAV-SAT data, Lua/RIO,
  receiver settings readback and persistence. Put optional display and
  diagnostic work in Lua where practical. Expose nonessential firmware
  diagnostics through a default-off build option and record flash and
  static SRAM deltas. Distribute companion Lua tools via the SD-card repo.
- Keep time-critical RF and mixer work outside optional UI, BLE processing
  and SD writes. Compare RF and mixer timing on the Mk3 under the same
  telemetry ratio, at K1000 when the bench receiver supports it. Attribute
  missed updates separately at the RF module, receiver and UI.

## RIO and tracking reference

Use a 200 Hz Mk3 Monitor feed and Yacht at 2.5 ms SCI on LE 2M for bench
comparisons. Keep USB CLI available while RIO uses BLE. Use the latest
complete state per stream and take a snapshot when the next hop can send.
Preserve timestamps through coalescing. Settings use the radio's validation,
save and readback path. Measure receiver-side sample age, long gaps and
reconnect separately from packet rate. Skip CH4 on the current Mk3 bench
until the right horizontal gimbal wire is repaired.

[Anchor firmware and bench findings](https://github.com/Doncuppjr/anchor/blob/main/AGENT.md) ·
[Yacht firmware guide](https://github.com/Doncuppjr/yacht/blob/main/AGENT.md)

## Current stack and release checks

The reference Mk3 uses AUX2/USART3 with the nRF54L15 Anchor at verified 4 Mbaud, and the Fold3 connects to Anchor over BLE. Yacht tracks independently at 2.5 ms SCI on LE 2M. The TX15 nRF52840/AUX3 setup remains the earlier reference. Use the capability and board definitions when selecting a port, and verify the actual pin and enable route. [Cross-project hardware matrix](docs/demos/TX15-ANCHOR-YACHT-PIPELINE.md)

RIO's Boomer and WipperSnapper layouts use the same EdgeTX APIs. Route changes through the firmware-owned model guard, field dependencies, save and readback. Keep SD, BLE and UI work out of the RF and mixer path. Test live readback in both layouts, including an ordinary reboot. Preserve both the live latest-value stream and the acknowledged settings path.

Use the [full firmware workflow](.github/workflows/build_fw.yml) to check standard target builds and the separate TX15/Mk3 Anchor Bluetooth artifacts. Run the Android workflow on the corresponding RIO revision. Bench-only fixtures and lifecycle options should never replace a published stock firmware configuration. [RIO agent guide](https://github.com/Doncuppjr/rio/blob/main/AGENTS.md) · [Anchor agent guide](https://github.com/Doncuppjr/anchor/blob/main/AGENT.md) · [Yacht agent guide](https://github.com/Doncuppjr/yacht/blob/main/AGENT.md)
