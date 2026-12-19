# EdgeTX, ANCHOR, YACHT and RIO integration

## Current Mk3 reference bench

| Component | Reference configuration |
| --- | --- |
| EdgeTX radio | RadioMaster TX16S Mk3. AUX2 is USART3 and is assigned to Bluetooth module. The bench saves USB Serial with CLI for unattended updates through AiPal. |
| Anchor | XIAO nRF54L15 on NCS 3.4.3. Early capabilities are queried at 57,600 baud and the verified reference selects 4 Mbaud. Use an nRF54LM20A or nRF52840 build appropriate to the installed module. |
| Yacht | XIAO nRF54L15 Sense with external 7Semi BMM350 on the bench. The public Yacht release targets XIAO nRF52840 Sense. Reference tracking is 2.5 ms SCI on LE 2M. |
| RIO | Android on the Fold3. Boomer and WipperSnapper share model controls, validation, save and readback. The Mk3 supplies Monitor at 200 Hz to Anchor and the phone link uses its negotiated interval. |
| Audio | RIO can render radio cue IDs through the phone. Matching Anchor firmware also supports the separate nice!nano speaker receiver and selected direct LE Audio bench configurations. |

Open **SYS → Tools → Bluetooth** to choose the tracker, trainer and audio roles. Use a matching [Anchor build and harness](https://github.com/Doncuppjr/anchor/blob/main/BOM.md), [Yacht firmware and sensor](https://github.com/Doncuppjr/yacht), and [RIO APK](https://github.com/Doncuppjr/rio). The radio owns the model, mixer and RF timing. RIO uses native views and the radio's model APIs over Anchor BLE. Live samples can coalesce to the latest source-stamped value. Settings and edits require an acknowledged transaction and fresh readback. UE interoperability is optional.

The [EdgeTX firmware workflow](https://github.com/Doncuppjr/edgetx/actions/workflows/build_fw.yml) packages the standard target builds and separate TX15 and Mk3 Anchor Bluetooth artifacts. Use a bench-enabled image for the unattended UF2 lifecycle. Start from the verified source and build on rtx3090. AiPal verifies the image, flashes it and checks that USB CLI returns. [Bench workflow](https://github.com/Doncuppjr/edgetx/blob/main/AGENTS.md)

## Original TX15 bench reproduction

This integration is maintained in the [Doncuppjr EdgeTX fork](https://github.com/Doncuppjr/edgetx).
It includes local changes awaiting EdgeTX upstream acceptance. Both the [tested fork main build](https://github.com/Doncuppjr/edgetx/tree/6800f84eb8753890c7090562cd590663e9719098)
and the earlier [EdgeTX 2.12 bench build](https://github.com/Doncuppjr/edgetx/tree/bench/tx15-anchor-yacht)
were tested on the TX15.

| Component | Source and build instructions |
| --- | --- |
| TX15 radio firmware and USB maintenance | This repository, [module update protocol](../development/bluetooth-usb-update.md) |
| ANCHOR bridge and bootloader | [Native ANCHOR on XIAO Sense](https://github.com/Doncuppjr/anchor/blob/main/platforms/nordic-nrf52840/docs/XIAO-VALIDATION.md) |
| YACHT head tracker and latency tools | [Native YACHT on XIAO Sense](https://github.com/Doncuppjr/yacht/tree/main/nordic-sci) |

## Build the TX15 firmware

Clone the fork with submodules. Use main for the trainer UART change and
500 Hz bench setup. For the recorded module-update tests, check out
commit `6800f84eb8753890c7090562cd590663e9719098` before building.

```sh
git clone --recurse-submodules https://github.com/Doncuppjr/edgetx.git
cd edgetx
git switch main
git submodule update --init --recursive
```

With the EdgeTX compiler dependencies available and Arm GNU Embedded
14.2.1 on `PATH`, configure and build the TX15 application using CMake
and Ninja. The Python interpreter needs Jinja2, PyYAML, and Pillow.

```sh
cmake -S . -B build-tx15 -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DPCB=TX15 -DCLI=ON -DBLUETOOTH=ON -DINTERNAL_GPS=ON
cmake --build build-tx15 --target arm-none-eabi-configure
cmake --build build-tx15/arm-none-eabi --target firmware
```

The resulting TX15 image is
`build-tx15/arm-none-eabi/firmware.uf2`. Save your radio model/settings
backup before switching firmware and use the TX15 UF2 bootloader for the
radio image. For the head-tracker timing tools on builds that include
the [Head Tracker App](tx15-head-tracker/README.md), also set
`-DDEBUG_TRAINER_TIMING=ON` in the TX15 firmware configuration. Both
`CLI` and this flag are required for `bttime` and `btlat` on those builds.

The 2.12 bench ref also builds with the EdgeTX development container
used for the recorded TX15 CI run. From that checkout, on an x86-64 Docker
host, run:

```sh
docker run --rm -v "$PWD:/src" -w /src \
  -e SRCDIR=/src -e FLAVOR=tx15 -e FIRMARE_TARGET=firmware \
  -e EXTRA_OPTIONS="-DCLI=ON -DBLUETOOTH=ON -DINTERNAL_GPS=ON" \
  ghcr.io/edgetx/edgetx-dev:2.12 ./tools/build-gh.sh
```

The container writes `tx15-d882f8a81.uf2` in the checkout.

## Wire and connect the trainer

1. Use two Seeed XIAO nRF52840 Sense boards and nRF Connect SDK 3.3.0 for
   the ANCHOR and YACHT builds. Follow the links above for their UF2
   builds, ANCHOR's Adafruit bootloader patches, and recovery.
2. Cross the TX15 Bluetooth UART and ANCHOR serial lines. TX15 PB9 goes
   to ANCHOR D7/P1.12 (RX), and TX15 PB8 goes to ANCHOR D6/P1.11 (TX).
   Connect TX15 PH11 to ANCHOR D0/P0.02 for active-low enable. Use 3.3 V
   logic and a common ground. The ANCHOR guide covers bench power wiring.
3. Keep the model disarmed and disconnect actuators for the benchmark.
   On the TX15, choose **SYS → Hardware → Bluetooth → Trainer**. Open
   the model's Bluetooth Trainer settings, select **Discover**, and
   pick YACHT's BLE address. Check that trainer inputs 1–3 change as the
   tracker moves. YACHT's USB `STATUS` should show `ccc=1`,
   `phy2m=1`, and `interval_us=875` on the validated SCI pair.
4. To test module updates, select **SYS → Hardware → Bluetooth → Update module**.
   With matching ANCHOR capabilities, **USB** offers Nordic UART DFU,
   with 460800 baud negotiated when available. The
   **Bluetooth (Nordic DFU)** option uses Nordic Legacy BLE DFU. The
   ANCHOR guide provides the package commands and identifies the
   application-only image.

## Fork main hardware validation

On November 28, 2026, the RadioMaster TX15 ran fork commit `6800f84eb`
with XIAO nRF52840 Sense boards for ANCHOR and YACHT. Both module-update
tests transferred the same 301,576-byte SCI-enabled ANCHOR application.

| Check | Result |
| --- | --- |
| Trainer after flashing TX15 | 875 µs connection interval at LE 2M, with 8 of 8 tagged test frames decoded |
| USB module update | Nordic UART DFU negotiated 460800 baud. START through STOP took 23.518 s. The bridge sent all 593 expected HCI packets and recorded zero errors or overruns. |
| Bluetooth module update | Nordic Legacy DFU wrote 244-byte packets. The bootloader validated the full image in 42.300 s and ANCHOR restarted after ACTIVATE. |
| Trainer after each update | Trainer returned to 875 µs at LE 2M, with 8 of 8 tagged frames decoded after each update. Press Back after Bluetooth DFU to restore Trainer. |

## Head Tracker App

Build the TX15 from this fork's `main`. For the Nordic firmware, the
tested builds were [ANCHOR `d65fee61`](https://github.com/Doncuppjr/anchor/tree/d65fee612094b0a6dcb9d6ce5f9718364de04c12)
and [YACHT `3c443893`](https://github.com/Doncuppjr/yacht/tree/3c44389377d682c8648b0f0a3b185c7b773c1e05).

1. Copy [Head Tracker.lua](tx15-head-tracker/Head%20Tracker.lua) to
   `/SCRIPTS/TOOLS/Head Tracker.lua` on the TX15 SD card.
2. Select a model that uses Bluetooth master trainer and connect YACHT
   through ANCHOR using the trainer setup above.
3. Open **SYS → Apps → Head Tracker** in EdgeTX 3. Check the YACHT and
   ANCHOR build IDs and the negotiated BLE interval. The App also shows
   the TX15 model and firmware, trainer frame rate and age, mixer period,
   and module diagnostic counters.
4. Press **Enter** to start or stop CSV logging. The App shows the filename
   and writes one row per second to `/LOGS/HeadTracker-*.csv` while it is open.

Live statistics and CSV logging work with the default firmware settings.
To reproduce the per-frame timing capture, use `CLI=ON` in the TX15 build
above and enable the timing probe in the ARM build directory after
`arm-none-eabi-configure` and before building `firmware`:

```sh
cmake -S . -B build-tx15/arm-none-eabi -DDEBUG_TRAINER_TIMING=ON
```

See the [App README](tx15-head-tracker/README.md) for the diagnostics protocol.

### 500 Hz CSV logging test

On November 28, 2026, the TX15 ran with the 500 Hz channel mapping below,
the timing probe enabled, and the App open for both runs. YACHT used an
875 µs BLE connection at LE 2M. Each run injected 160 tagged roll samples
before YACHT's sensor fusion and timed each sample to the first matching
CRSF channel frame from the ELRS receiver.

| CSV logging | Median | p95 | Matched at TX15 and receiver | CRSF frames/s | CRC errors |
| --- | ---: | ---: | ---: | ---: | ---: |
| Off | 6.970 ms | 7.999 ms | 160/160 | 500.82 | 0 |
| On | 6.722 ms | 7.868 ms | 160/160 | 500.80 | 0 |

The active CSV grew from 392 to 2,483 bytes. The median and p95 differed
by 0.248 ms and 0.131 ms respectively, within the 1.15–1.44 ms
clock-alignment uncertainty. The test detected no logging penalty.

## Optional compass on YACHT

The current YACHT hardware uses a BMM350 on the XIAO Sense D4/D5 I²C bus
to correct gyro yaw drift. The firmware also supports earlier QMC5883L builds.
Use the [YACHT calibration and verification guide](https://github.com/Doncuppjr/yacht/blob/main/nordic-sci/README.md#optional-magnetometer-heading-reference)
to calibrate the installed compass, align pitch and roll to the goggles, and
reproduce the yaw recovery and motion tests. The device-specific calibration
headers are generated on the bench. The existing Trainer pairing and
Head Tracker App setup above also apply to the calibrated YACHT build.

The calibrated YACHT negotiated 875 µs at LE 2M in the hardware test.
The magnetometer and goggle trials measured sensor behavior on YACHT.
The 500 Hz results below describe the earlier receiver latency benchmark.

## Reproduce the receiver latency benchmark

### Earlier full-resolution channel mapping

Use a TX15 bench model with trainer input 8 routed to RF channel 11 for
the diagnostic sequence, and trainer roll (input 1) routed to RF
channel 12. Use full-resolution channels at ordinary scaling. Bind an
ELRS receiver configured for CRSF serial output. Connect its TX to the
capture host's UART RX with a shared ground and compatible logic levels.
Power the receiver according to its board documentation.

Connect YACHT and the TX15 to the Linux capture host via USB serial.
Run the YACHT tool from its checkout, substituting your device paths:

```sh
python3 -m pip install pyserial
python3 nordic-sci/tools/measure_gyro_link.py gyro-link.json --count 100 \
  --yacht /dev/ttyACM0 --tx15 /dev/ttyACM1 --receiver /dev/ttyAMA0
```

The tool replaces individual gyro samples before fusion, tags their
trainer frames, and timestamps matched CRC-valid CRSF outputs. The
recorded Nordic bench had a median of 11.3 ms from YACHT Bluetooth
submission to receiver output, at about 334 CRSF channel frames per
second. Timing distributions depend on the radio model and ELRS packet
configuration. A receiver match requires both the sequence tag and the
expected roll value.

### 500 Hz bench model

Build the TX15 firmware from this fork's `main` using the instructions
above. Commit `bd711ea908e915e3d0594e12d2618a85e65111b2` contains the
UART scheduling change. The UART drain runs inside the mixer task
immediately before mixer calculations. The ELRS module still controls the mixer cadence through
CRSF mixer sync.

Use a separate bench model with Bluetooth Trainer set to **Master/Bluetooth**.
Assign these sources in **Mixes** at 100% weight, with no switch, offset,
or trim. Set the output endpoints for CH1–CH4 to −97.8% and +97.8%
to reproduce the tested model's scaling.

| RF output | EdgeTX mix source | Purpose |
| --- | --- | --- |
| CH1 | TR8 | Diagnostic sequence tag |
| CH2 | TR1 | Head tracker roll |
| CH3 | TR2 | Head tracker pitch |
| CH4 | TR3 | Head tracker yaw |
| CH5 | MAX at −100% weight | Hold the bench model disarmed |

Use the internal ELRS module and an ELRS 4.x serial receiver. The test
used a Happymodel EP1/EP2 running ExpressLRS 4.1.0 in the FCC/ISM region.
Set the **Packet Rate** to plain **500Hz** and **Switch Mode** to **Wide**.
At this packet rate, CH1–CH4 carry proportional values in every RC
packet. Connect receiver TX to the capture host's RX at 420000 baud.
For the **333Hz Full** baseline, use a full-resolution switch mode
and the same channel mapping.
[ExpressLRS switch modes](https://www.expresslrs.org/software/switch-config/)

Use the [YACHT capture tool at the recorded revision](https://github.com/Doncuppjr/yacht/blob/5fdadf0ecd873b034800a313c6156d03d5c96e74/nordic-sci/tools/measure_gyro_link.py).
From that YACHT checkout, create a temporary copy that reads CH1 and CH2
and applies the bench output scaling. Substitute your serial device paths.

```sh
capture_dir=$(mktemp -d)
python3 -m venv "$capture_dir/venv"
"$capture_dir/venv/bin/python" -m pip install pyserial
capture_tool="$capture_dir/measure_gyro_link_ch1_ch2.py"
python3 - "$capture_tool" <<'PY'
from pathlib import Path
import sys

source = Path('nordic-sci/tools/measure_gyro_link.py').read_text()
for old, new, expected_count in (
    ('((channels >> 110) & 2047, (channels >> 121) & 2047)',
     '(channels & 2047, (channels >> 11) & 2047)', 1),
    ('992 + 1.6 *', '992 + (1.6 * 0.978) *', 2),
    ('abs(r[1] - expected_tag) <= 1.25', 'abs(r[1] - expected_tag) <= 2.5', 1),
    ('abs(r[2] - expected_roll) <= 1.5', 'abs(r[2] - expected_roll) <= 2.5', 1),
):
    assert source.count(old) == expected_count, old
    source = source.replace(old, new)
Path(sys.argv[1]).write_text(source)
PY
PYTHONPATH="$PWD/nordic-sci/tools" "$capture_dir/venv/bin/python" "$capture_tool" gyro-link-500hz.json \
  --count 160 --yacht /dev/ttyACM0 --tx15 /dev/ttyACM1 --receiver /dev/ttyAMA0
```

### Recorded 500 Hz results

The November 28, 2026 runs used an instrumented build with the same
trainer UART scheduling change and CH1/CH2 bench mapping. The test injects a
synthetic roll gyro sample before fusion and ends at the first CRC-valid
receiver frame with the matching tag and roll value. It uses USB clock
alignment to compare timestamps from YACHT and the capture host.

| Measurement | 333 Hz Full | 500 Hz |
| --- | ---: | ---: |
| Synthetic gyro sample to receiver CRSF, median | 9.247 ms | 6.920 ms |
| Synthetic gyro sample to receiver CRSF, p95 | 11.535 ms | 8.371 ms |
| Matched samples at TX15 | 160/160 | 160/160 |
| Matched samples at receiver | 131/160 | 160/160 |
| Receiver CRSF channel frames/s | 333.48 | 500.75 |
| Receiver CRSF CRC errors during capture | 0 | 0 |

The 500 Hz run reduced measured median latency by 2.327 ms and p95
latency by 3.164 ms. The TX15 mixer period had a median of 2.00 ms
at 500 Hz. The YACHT–ANCHOR link held at 875 µs and LE 2M in both runs.
The latency statistics use the samples matched at the receiver.


## Earlier ESP32-C5 demonstration

The [ANCHOR browser installer](https://doncuppjr.github.io/anchor/)
provisions supported ESP32 boards. The generic `AT+OTA` extension
uses the compatible module's OTA mode. Keep direct USB, UART DFU, and
application-only OTA images separate as described in the ANCHOR guides.
