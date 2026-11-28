# Head Tracker App for EdgeTX 3

Copy `Head Tracker.lua` to `/SCRIPTS/TOOLS/` on the TX15 SD card.
Open **SYS → Apps → Head Tracker** with a Bluetooth master trainer model.
The screen reads the active model, EdgeTX version, live trainer traffic,
mixer period, and the module diagnostics. An unavailable or stale field
is shown as a dash. RF mode is the raw EdgeTX `RFMD` telemetry value when
the model has that sensor available.

Press **Enter** to start or stop CSV logging. The App saves one row
per second to `/LOGS/HeadTracker-*.csv` while it is open. The log includes
timestamps, the active model, build IDs, and diagnostic counters. The
firmware and radio settings are managed by the existing EdgeTX screens.

The YACHT and ANCHOR build IDs are abbreviated Git revisions captured
when CMake configures their firmware. Reconfigure after checking out a
different revision. YACHT's four counters wrap at 2²⁴. ANCHOR reports its
UART mailbox supersedes separately from YACHT's rejected notifications.

## Build options

Build the TX15 as in the [reproduction guide](../TX15-ANCHOR-YACHT-PIPELINE.md).
Use `-DDEBUG_TRAINER_TIMING=ON` with the TX15 firmware configuration
for `bttime`, `btlat`, and `btmix`. The normal build leaves this option
off and still provides live diagnostic counters and CSV logging.

## Transport

YACHT exposes an independent, read-only BLE diagnostics characteristic.
ANCHOR polls it at one-second intervals. On the 115200-baud trainer UART,
ANCHOR sends a record after a trainer frame when the trainer mailbox has
no newer sample waiting. It cycles six records at least 165 ms apart.

The sideband uses the existing byte stuffing, fixed 14-byte frame size
and XOR checksum. Byte 0 is type `0x91`, byte 1 is schema version 1,
byte 2 is the record ID, bytes 3–10 are two little-endian u32 values,
bytes 11–12 are auxiliary data, and byte 13 is the checksum.

| Record | First value | Second value | Byte 11 |
| --- | --- | --- | --- |
| 0 | ANCHOR build | BLE interval in µs | Receive PHY |
| 1 | Valid BLE trainer frames | UART mailbox supersedes | 0 |
| 2 | UART submission errors | UART aborts | 0 |
| 3 | YACHT build | IMU samples | 0 |
| 4 | YACHT notifications submitted | Notifications skipped | 0 |
| 5 | YACHT sensor errors | Invalid BLE trainer frames at ANCHOR | 0 |

EdgeTX reads the decoded counters through `getTrainerDiagnostics()`.
Lua renders the screen and writes CSV from the UI task. Unknown record
types and versions are ignored, and the trainer channels retain their
existing meaning.
