# TX15 GPS diagnostics

Use the TX15 firmware built with internal GPS enabled and the NAV-SAT Lua
binding. Copy [TX15 GPS.lua](TX15%20GPS.lua) to the radio SD card at
/SCRIPTS/TOOLS and open **TX15 GPS** from **SYS → Tools**.

- **Overview** shows the navigation fix, position, HDOP, satellite totals
  and strongest reported signal.
- **Satellites** lists the constellation, satellite ID, C/N₀ in dB-Hz, use in
  the navigation solution, elevation, azimuth and tracking status. The dial
  scrolls the list. A dash in the signal column means the receiver reports no
  C/N₀ for that satellite.
- **Sky plot** shows the estimated location of each satellite with valid
  geometry above the horizon. A filled dot means the satellite is used.
  Dot size represents C/N₀. The outer ring is the horizon and the center
  is directly overhead. Labels use G for GPS, E for Galileo, C for BeiDou,
  R for GLONASS, S for SBAS, J for QZSS, N for NavIC and I for IMES.
- **Settings** shows the receiver's readback for GPS, Galileo, BeiDou,
  GLONASS, QZSS, SBAS, the navigation rate, and UART baud. Turn the dial to
  select a row, press **ENTER** to edit, turn to choose, then press
  **ENTER** again to apply. **EXIT** cancels an edit. The measured position
  rate is shown separately from the configured rate. Confirmed changes are
  saved on the TX15 SD card under /RADIO and restored when UBX GPS connects
  after boot. Receiver writes use RAM. The saved baud is tried with the
  verified handshake. If 230400 fails, EdgeTX tries 115200 while retaining
  the saved preference. The Settings page shows the restore result.
- **PAGE up/down** changes views. On the three diagnostic views, **ENTER** starts or stops the existing
  one-sample-per-second navigation CSV in /LOGS.

The receiver can report satellites before it has a position fix. The radio
polls NAV-SAT about every three seconds while reports are fresh and
about once per second when they are missing or stale. Reports are marked
stale after five seconds. On the TX15 with a u-blox M10 SPG 5.10 receiver,
EdgeTX sets the NMEA GSV output to every fifth navigation epoch in receiver
RAM. This leaves UART capacity for NAV-SAT responses while keeping the
receiver's navigation update rate.
It keeps up to 64 records from the latest valid frame. Satellite totals and
maximum C/N₀ cover the full frame even when the list is truncated.

Lua scripts can call getTxGPSSatellites() for a fresh snapshot or pass the
previous sequence number to get metadata without rebuilding the unchanged
satellite array. The binding returns nil until a valid UBX NAV-SAT frame
arrives and omits the satellite array when the snapshot is stale. This binding
requires a UBX receiver. The Overview page and CSV also work on earlier
firmware that provides getTxGPS().

For the experimental TX15 UART change, use `gps baud 230400` from the
radio's USB serial console, then `gps status`. EdgeTX sends a RAM-only
receiver setting at the old speed, changes the radio's UART after a short
settling delay, and checks the receiver's baud setting by readback at the
new speed. If verification fails it tries to return both ends to 115200.
Use `gps baud 115200` to switch back by request. The measured NAV-PVT
interval in `gps status` can be used to verify a navigation-rate request.
