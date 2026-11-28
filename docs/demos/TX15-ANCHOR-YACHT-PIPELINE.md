# TX15, ANCHOR and YACHT bench reproduction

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

Clone the fork with submodules. Check out the recorded main-build commit
to reproduce the November 28 hardware test.

```sh
git clone --recurse-submodules https://github.com/Doncuppjr/edgetx.git
cd edgetx
git switch --detach 6800f84eb8753890c7090562cd590663e9719098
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
radio image. The `CLI` option enables the `bttime` and `btlat`
commands used by the YACHT timing tools.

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

## Reproduce the receiver latency benchmark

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

## Earlier ESP32-C5 demonstration

The [ANCHOR browser installer](https://doncuppjr.github.io/anchor/)
provisions supported ESP32 boards. The generic `AT+OTA` extension
uses the compatible module's OTA mode. Keep direct USB, UART DFU, and
application-only OTA images separate as described in the ANCHOR guides.
