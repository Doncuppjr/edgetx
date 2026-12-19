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
- Bench models use saved USB Serial with VCP CLI. Check the active model
  before `set bench apply`, which also disables its throttle warning.
  Keep that setting scoped to the selected bench model. Verify an ordinary
  reboot as well as an unattended UF2 cycle. Use physical recovery only
  after diagnosing the USB or startup failure.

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
