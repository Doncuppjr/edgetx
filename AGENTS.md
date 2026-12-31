# EdgeTX contributor guide

This guide covers EdgeTX firmware, Companion and simulator work. Read the relevant directory instructions and the current branch before editing. Preserve any local bench and recovery instructions. This document grants no permission to publish, change radio settings or flash a device.

## Keep project knowledge current

Whenever you discover or correct a core concept, organizational convention, implementation method, invariant, or repeatable troubleshooting or verification procedure, update the relevant AGENTS.md during the same task. Include findings made while debugging, reviewing a PR or interpreting a hardware result.

1. Verify the finding against current source, a test, or a reproducible observation. Use model output and historical discussions as leads. Check whether the proposed change actually merged and still applies.
2. Put a project-wide rule here. Put subsystem detail in the nearest applicable AGENTS.md and link it here when the location would be hard to find. Keep host names, device identifiers and recovery settings in the local bench guide.
3. State what to do, why it matters, how to verify it and when it applies. Cite a path and symbol, test, commit or PR. Label branch-specific behavior. Correct or remove superseded advice in place.
4. Before finishing, ask whether another contributor would have to rediscover anything learned in this task. Add missing guidance, check its references, and mention the update in the handoff. If nothing new was learned, leave the file alone.

Use one short entry per durable finding. Link longer design notes, measurements and runbooks. Keep temporary errors, open hypotheses, personal data, secrets and private discussions out. Keep unrelated guide edits local or in a separate documentation change. If writes are unavailable, supply a proposed entry and identify the destination.

**Example entry**

> **Unexpected mixer period.** Read the module requests before attributing a timing change to UI work. In radio/src/mixer_scheduler.cpp, `getMixerSchedulerPeriod()` checks the internal request before the external request, then the applicable USB joystick and default periods. Verify the active configuration and measured intervals on the same model before and after the change.

## Start with scope and evidence

- Record the repository, branch, base SHA, working tree status and submodule revisions. Preserve unrelated edits. Check local instructions in each affected tree.
- State the user-visible outcome, board capabilities, affected build profiles and smallest acceptance test. Reproduce defects on the intended base whenever possible.
- Follow a working example across configuration, implementation, callers, persistence and tests. Use `git log -S` or -G and `git blame` to find the originating change. Follow linked PRs for rejected approaches and constraints.
- When the optional EdgeTX decision database is available, join decisions.id to evidence.id. Search decision, reason and question, then inspect the linked evidence URL, SHA, kind and date. A review question, experiment or unconfirmed merge is not project policy. Prefer current code and tests when historical advice differs.
- Keep each upstream PR focused on one reviewable change. Separate a dependency migration from performance recovery, storage changes, optional diagnostics and local automation. Preserve working experiments separately. See [the migration scope review](https://github.com/EdgeTX/edgetx/pull/8367#issuecomment-8163245317).

## Apply lessons from other projects

Use Ask EdgeTX or a source search to find projects that face the same failure, even when they share no code with EdgeTX. Search for the constraint, such as recovering after a dropped byte, alongside the feature name.

- Trace the idea to source or a test at a specific revision. Use reviews to understand tradeoffs. Verify what shipped separately against the relevant release tag.
- Identify the assumption that makes the approach work. Check who owns the data, when it can change, and what happens if a deadline is missed. A flight controller and a handset can use the same protocol yet require different responses to lost data.
- Turn the idea into an EdgeTX test that would expose a wrong assumption. In the review, distinguish the external example, current EdgeTX behavior and proposed change. Cite the local path and test before treating the behavior as established.
- When a prototype benefits several callers, compare it with an improvement to the shared implementation. Prefer the shared path when it preserves the contract and meets the timing and memory budgets. Document the measured constraint behind any exception.

## Find the owner of a change

Paths below are relative to the EdgeTX checkout. Use the definitions in the checked-out revision, especially across release and experimental branches.

| Area | Start here | Trace next |
|---|---|---|
| Target selection | radio/src/CMakeLists.txt | PCB and PCBREV, target CMake definitions, FLAVOUR, CPU, GUI_DIR and board sources |
| Board resources | radio/src/boards/hw_defs/ and radio/src/targets/ | Board wiring, driver selection, generated definitions and enabled build options |
| Serial and GNSS | radio/src/serial.cpp, radio/src/gps.cpp | radio/src/gps_nmea.cpp, radio/src/gps_ubx.cpp, port configuration, display, telemetry and Lua |
| Scheduling | radio/src/tasks.cpp, radio/src/mixer_scheduler.cpp | radio/src/mixer.cpp, radio/src/pulses/ and module feedback |
| Protocols | radio/src/pulses/ and radio/src/telemetry/ | Frame validation, synchronization, sensor identity, units and consumers |
| Model and radio settings | radio/src/datastructs.h, radio/src/storage/sdcard_yaml.cpp | radio/src/storage/yaml/, Companion storage and round-trip tests |
| Color display | radio/src/gui/colorlcd/ | LvglWrapper.cpp, lcd.cpp, libui/, board LCD driver and simulator flush |
| Script interfaces | radio/src/lua/ | Registration, feature guards, widget callbacks, telemetry queues and SD-card scripts |
| Desktop and web | companion/src/firmwares/boardjson.cpp, companion/src/storage/yaml.cpp, fw.json | Hardware capability data, generated radio lists and simulator configurations |
| Build and test | docs/building/, Justfile, radio/src/tests/ | tools/commit-tests.sh, .github/workflows/build_fw.yml and codegen_drift.yml |
| Boot and recovery | radio/src/bootloader/CMakeLists.txt, target boot sources | Linker layout, image format, physical recovery and return to application |

## Hardware and feature boundaries

- Inventory eligible targets from the board and port definitions. Check direction, pins, power or enable signals, supported baud rates, DMA, available RAM and flash. Keep wiring quirks in target definitions. Share behavior through capability checks.
- Keep receiver model and protocol independent of handset identity. Verify a working resource is actually exposed by the build. A header can exist while the AUX port is disabled. A defined baud rate alone does not complete a GPS integration. See [V12 AUX](https://github.com/EdgeTX/edgetx/pull/7761) and [GX15 GPS](https://github.com/EdgeTX/edgetx/pull/7747).
- Trace supported settings through firmware, Companion, saved data and readback. Prefer capabilities derived from firmware and its selected options over a second family table. See [Companion capabilities](https://github.com/EdgeTX/edgetx/pull/7881).
- For GPS and RIO work, use shared GNSS data and settings APIs where present. Test onboard and compatible AUX receivers, satellite data, Lua, configuration readback and persistence. Check each consumer for a narrower board guard.
- Keep essential timing, transactions and recovery in firmware. Put optional diagnostics and visualizations in standalone Lua tools when a small API suffices. Gate nonessential firmware diagnostics behind a default-off build option suitable for CloudBuild. Register APIs only where supported. Tools should explain missing capabilities. Coordinate distributable scripts with EdgeTX/edgetx-sdcard.

## Timing, telemetry and persistence

- Record internal and external module requests, RF packet rate, receiver state, USB mode and actual mixer period. A 150 Hz request corresponds to about 6,667 microseconds. Do not infer the reason from a script or screen alone. Never silently force a rate to improve a comparison.
- Compare matched windows with and without the workload. Report sample count, interval range, jitter or late intervals, and mixer execution time separately. Equal averages can hide outliers.
- Check framing, scaling, signedness, precision, sensor identity and units at both ends. Keep GPS and barometric altitude distinct. See [CRSF altitude](https://github.com/EdgeTX/edgetx/pull/6995) and [Ghost heading](https://github.com/EdgeTX/edgetx/pull/7883).
- For shared telemetry queues, enumerate every producer and consumer, including interrupt and task contexts. Verify locking, lifetime, overflow and reset behavior on every path. See [Lua telemetry review](https://github.com/EdgeTX/edgetx/pull/7773).
- For new persisted fields test old data, defaults, reset, sparse entries, save, reload, power cycle and Companion round trips. Exercise absent and malformed fields. See [script data persistence](https://github.com/EdgeTX/edgetx/pull/7562).
- Test parser recovery with a valid frame, malformed or truncated input, then another valid frame. Split the stream across reads. Check that rejected data cannot update a sensor and the next valid frame reaches its consumer exactly once. Compare [ExpressLRS telemetry tests](https://github.com/ExpressLRS/ExpressLRS/blob/4d7e86cbf0b5f872937e81d8bad69171263b1b16/src/test/test_telemetry/test_telemetry.cpp) with `Crossfire.frameParser_badFrames` in `radio/src/tests/crossfire.cpp`. The EdgeTX test needs `CROSSFIRE` and `HARDWARE_EXTERNAL_MODULE` and returns early if driver initialization fails. Verify the assertions ran.
- For telemetry consumers, test never received, valid zero, aging, expired and recovered readings. In `radio/src/telemetry/telemetry_sensors.h`, an old sample can still satisfy `isAvailable()`. Check `isOld()` and `isFresh()` separately and trace the result through `radio/src/lua/api_general.cpp`. Decide whether each consumer should display a last-known value, flag it stale or stop using it. Test loss of one sensor while other telemetry continues.

## Display and performance

- For LVGL migrations, update the existing `radio/src/gui/colorlcd/lv_conf.h`. Use current APIs at call sites, resolve deprecation warnings and keep necessary adapters in `LvglWrapper.h`. Avoid shadowing the library's `lvgl.h` or masking API renames with macros. [Maintainer review](https://github.com/EdgeTX/edgetx/pull/8367#issuecomment-8201924691)
- LVGL 9 can render a queued label after its event callback returns. In `libui/file_browser.cpp`, keep the filename offset intact and use a separate descriptor for the icon. Size date and time labels from font line height and recheck outline padding when changing renderer versions.
- Verify the live clock, focused model name and Storage list at both 480×320 and 800×480. Use a live widget or theme editor for the clock. A theme thumbnail can contain a static image. [Regression examples](https://github.com/EdgeTX/edgetx/pull/8367#issuecomment-8203006924)
- Establish the checked-out LVGL revision from .gitmodules and `git submodule status`. Inspect the application and loader link maps separately. On the migration snapshot 32591679, the color application and simulator use LVGL 9.6.1 while the loader retains LVGL 8. This distinction is specific to [PR 8367](https://github.com/EdgeTX/edgetx/pull/8367).
- Trace invalidation, object traversal, draw submission, blending, buffer ownership, flush completion and display transfer separately. Check rotation, clipping, partial flushes, final-buffer swap and simulator shutdown with a pending flush.
- Verify pixel format, alpha rounding, stride, odd widths, allocation lifetime and buffer ownership. Keep reference screenshots intact when diagnosing a regression. Test transparent overlaps and repeated screen creation and destruction.
- On cached targets document CPU and DMA ownership and cache maintenance before enabling hardware acceleration. Profile layout and redraws before adding caches. See [H7 cache history](https://github.com/EdgeTX/edgetx/pull/6310) and [busy list layout](https://github.com/EdgeTX/edgetx/pull/4861).
- Separate flash storage, startup decompression, runtime glyph rendering and dynamic memory. Preserve the existing LZ4 baseline for comparisons. Check CN, TW and JP on constrained F429 targets even if English links.
- Match compiler, optimization level, fonts, scene, board, resolution, model and timing. Separate warm-up and pixel verification from timed samples. Report medians, tail latency and repeatability. Headless F4 tests exclude physical display transfer. Emulator instruction counts and hardware elapsed time measure different things.

## Build, generation and validation

Initialize submodules in a clean checkout before building. Inspect local submodule changes before updating an existing checkout. Use the host setup in docs/building/ and the workflow for the branch. Example from the repository root for a TX15 release build with Lua and a separate native simulator build on Linux:

~~~sh
git submodule update --init --recursive
cmake -S . -B build/tx15 -G Ninja -DPCB=TX15 -DLUA=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/tx15 --target firmware
cmake -S . -B build/sim-tx15 -G Ninja -DEdgeTX_SUPERBUILD=OFF \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchain/native.cmake" -DNATIVE_BUILD=ON \
  -DDISABLE_COMPANION=ON -DPCB=TX15 -DLUA=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build/sim-tx15 --target simu gtests-radio
(cd build/sim-tx15 && ./gtests-radio)
~~~

These commands are for upstream build verification. Use the dedicated bench profiles for hardware deployment.

- Keep separate build directories for different targets, revisions, languages and diagnostic profiles. Reconfigure a warm tree after source changes. Verify the embedded revision, CMake cache and linker map. A previous BIN can survive a failed build.
- Use the Justfile as the index of generators. Run the applicable recipe and inspect generated diffs. Use `just gen-yaml` for YAML parsers, `just gen-fonts` for fonts, `just gen-radios` for the web radio list, `just gen-simstr` for simulator strings and `just gen-icons` for icons. Avoid unrelated generated churn.
- Run `just check` for radio macros, hardware definitions and icons. Run `python3 tools/check_includes.py` for include policy. Check `git diff --check` and the staged diff. Use targeted tests first, then the relevant suite and CI matrix.
- Build each eligible target and a representative ineligible target. Verify disabled and enabled configurations. Measure flash and static SRAM deltas for optional firmware features. Report actual linked sizes and overflow amounts separately. Identify the missing capability or build blocker for exclusions.
- Test eligible features on available hardware, including TX15 and TX16S Mk3 where applicable. Distinguish compilation, simulator checks and hardware tests. A green CI run covers only the configurations it actually built.

## Bench boundary and handoff

Preserve unattended updates on all test builds. Keep bench-only commands and loader modifications separate from normal distribution and unrelated PRs. Consult the bench runbook below and [diagnostic branch](https://github.com/Doncuppjr/edgetx/tree/codex/lvgl96-bench/tools/bench) before flashing.

- Build verified source on rtx3090 and use AiPal for USB identity, verification, flashing and live checks when using this bench. Check storage health first. Stop before writes on I/O errors, an aborted journal or a dead controller.
- Match serial number, board identity, image profile, source SHA and artifact SHA-256. Preserve the installed loader and physical recovery path. Keep saved USB and warning changes confined to the authorized bench model.
- TX16S Mk3 and TX15 use their own matching UF2 lifecycle tools. Never interchange images or rely on serial alone. GX12 uses native USB/BIN. Never send reboot dfu or reboot uf2 to GX12. Require a successful read-only preflight, verified application CRC and unchanged loader CRC.
- Require automatic CLI return, a real version or status response and feature checks. Verify an ordinary reboot after loader or USB setting changes. A completed file copy proves only transfer.
- End with the commit, build profiles, boards built, hardware tested, tests passed or blocked, remaining risks, and any new AGENTS.md knowledge. Keep artifacts and raw data outside the source diff unless they belong to the requested change.

## EdgeTX bench development

- Check pack voltage before flashing and periodically during extended runs. USB enumeration and a saved setting permitting charging do not establish that the battery is gaining charge. Stop on abnormal voltage or emergency mode. Verify power independently before attributing a reset to the UI.
- The bench TX15 and Mk3 can report the same USB serial. Match the model-specific serial device path, storage identity and UF2 Board-ID. After reboot, query the running revision and use a command supported by that build.
- A live framebuffer can change during serial readback. If bands appear, repeat with shorter reads (two rows worked on the TX15) and compare with the physical display or a synchronized snapshot before reporting a rendering defect.

### Unattended build and flash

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

### GX12 unattended USB/BIN updates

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

### Hardware coverage and review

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

### RIO and tracking reference

Use a 200 Hz Mk3 Monitor feed and Yacht at 2.5 ms SCI on LE 2M for bench
comparisons. Keep USB CLI available while RIO uses BLE. Use the latest
complete state per stream and take a snapshot when the next hop can send.
Preserve timestamps through coalescing. Settings use the radio's validation,
save and readback path. Measure receiver-side sample age, long gaps and
reconnect separately from packet rate. Skip CH4 on the current Mk3 bench
until the right horizontal gimbal wire is repaired.

[Anchor firmware and bench findings](https://github.com/Doncuppjr/anchor/blob/main/AGENT.md) ·
[Yacht firmware guide](https://github.com/Doncuppjr/yacht/blob/main/AGENT.md)

### Current stack and release checks

The reference Mk3 uses AUX2/USART3 with the nRF54L15 Anchor at verified 4 Mbaud, and the Fold3 connects to Anchor over BLE. Yacht tracks independently at 2.5 ms SCI on LE 2M. The TX15 nRF52840/AUX3 setup remains the earlier reference. Use the capability and board definitions when selecting a port, and verify the actual pin and enable route. [Cross-project hardware matrix](docs/demos/TX15-ANCHOR-YACHT-PIPELINE.md)

RIO's Boomer and WipperSnapper layouts use the same EdgeTX APIs. Route changes through the firmware-owned model guard, field dependencies, save and readback. Keep SD, BLE and UI work out of the RF and mixer path. Test live readback in both layouts, including an ordinary reboot. Preserve both the live latest-value stream and the acknowledged settings path.

Use the [full firmware workflow](.github/workflows/build_fw.yml) to check standard target builds and the separate TX15/Mk3 Anchor Bluetooth artifacts. Run the Android workflow on the corresponding RIO revision. Bench-only fixtures and lifecycle options should never replace a published stock firmware configuration. [RIO agent guide](https://github.com/Doncuppjr/rio/blob/main/AGENTS.md) · [Anchor agent guide](https://github.com/Doncuppjr/anchor/blob/main/AGENT.md) · [Yacht agent guide](https://github.com/Doncuppjr/yacht/blob/main/AGENT.md)
