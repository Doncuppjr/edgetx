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
- **PAGE up/down** changes views. **ENTER** starts or stops the existing
  one-sample-per-second navigation CSV in /LOGS.

The receiver can report satellites before it has a position fix. The radio
polls NAV-SAT about every three seconds and marks it stale after five seconds.
It keeps up to 64 records from the latest valid frame. Satellite totals and
maximum C/N₀ cover the full frame even when the list is truncated.

Lua scripts can call getTxGPSSatellites() for a fresh snapshot or pass the
previous sequence number to get metadata without rebuilding the unchanged
satellite array. The binding returns nil until a valid UBX NAV-SAT frame
arrives and omits the satellite array when the snapshot is stale. This binding
requires a UBX receiver. The Overview page and CSV also work on earlier
firmware that provides getTxGPS().
