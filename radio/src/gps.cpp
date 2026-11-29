/*
 * Copyright (C) EdgeTX
 *
 * Based on code named
 *   opentx - https://github.com/opentx/opentx
 *   th9x - http://code.google.com/p/th9x
 *   er9x - http://code.google.com/p/er9x
 *   gruvin9x - http://code.google.com/p/gruvin9x
 *
 * License GPLv2: http://www.gnu.org/licenses/gpl-2.0.html
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

/*
 * This file is based on code from Cleanflight project
 * https://github.com/cleanflight/cleanflight
 *
 * Cleanflight is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Cleanflight is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Cleanflight.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "edgetx.h"
#include "gps.h"
#include "gps_nmea.h"
#include "gps_ubx.h"
#include <ctype.h>

gpsdata_t gpsData;
// GPS parsing and Lua both run in the main task. Keep the last complete
// snapshot separate from the frame being received.
static GpsNavSatSnapshot lastNavSat;
static bool hasNavSat = false;
static int gpsProtocol = -1;
uint8_t gpsGetProtocol() { return gpsProtocol < 0 ? 0 : gpsProtocol; }

static bool gpsRecent(uint32_t tick)
{
  return tick != 0 && uint32_t(get_tmr10ms() - tick) <= 200; // 2 seconds
}

bool gpsUbxQualityFresh()
{
  return gpsProtocol == GPS_PROTOCOL_UBX && gpsRecent(gpsData.lastUbxPvtTick) &&
         gpsData.fix != 0;
}

bool gpsHdopFresh()
{
  return gpsData.fix && gpsData.hdop != 0 && (
    (gpsProtocol == GPS_PROTOCOL_UBX && gpsRecent(gpsData.lastHdopTick)) ||
    (gpsProtocol == GPS_PROTOCOL_NMEA && gpsRecent(gpsData.lastGgaTick)));
}

bool gpsNavigationFresh()
{
  return gpsData.fix && (
    (gpsProtocol == GPS_PROTOCOL_UBX && gpsRecent(gpsData.lastUbxPvtTick)) ||
    (gpsProtocol == GPS_PROTOCOL_NMEA && gpsRecent(gpsData.lastGgaTick)));
}

void gpsPublishNavSat(const GpsNavSatSnapshot& snapshot)
{
  lastNavSat = snapshot;
  hasNavSat = true;
  gpsData.ubxSatCount++;
  gpsData.ubxSatsVisible = snapshot.reported;
  gpsData.ubxMaxCn0 = snapshot.maxCn0;
  gpsData.ubxSatsUsed = snapshot.used;
}

const GpsNavSatSnapshot* gpsGetNavSat()
{
  return gpsProtocol == GPS_PROTOCOL_UBX && hasNavSat ? &lastNavSat : nullptr;
}

bool gpsRfFresh()
{
  const auto* sat = gpsGetNavSat();
  return (sat && uint32_t(get_tmr10ms() - sat->tick) <= GPS_NAV_SAT_MAX_AGE) ||
         (gpsProtocol == GPS_PROTOCOL_NMEA && gpsRecent(gpsData.lastGsvTick));
}

const etx_serial_driver_t* gpsSerialDrv = nullptr;
void* gpsSerialCtx = nullptr;

#define DIGIT_TO_VAL(_x)    (_x - '0')

uint32_t GPS_coord_to_degrees(const char * coordinateString)
{
  const char * fieldSeparator, * remainingString;
  uint8_t degrees = 0, minutes = 0;
  uint16_t fractionalMinutes = 0;
  uint8_t digitIndex;

  // scan for decimal point or end of field
  for (fieldSeparator = coordinateString; isdigit((unsigned char) *fieldSeparator); fieldSeparator++) {
    if (fieldSeparator >= coordinateString + 15)
      return 0; // stop potential fail
  }
  remainingString = coordinateString;

  // convert degrees
  while ((fieldSeparator - remainingString) > 2) {
    if (degrees)
      degrees *= 10;
    degrees += DIGIT_TO_VAL(*remainingString++);
  }
  // convert minutes
  while (fieldSeparator > remainingString) {
    if (minutes)
      minutes *= 10;
    minutes += DIGIT_TO_VAL(*remainingString++);
  }
  // convert fractional minutes
  // expect up to four digits, result is in
  // ten-thousandths of a minute
  if (*fieldSeparator == '.') {
    remainingString = fieldSeparator + 1;
    for (digitIndex = 0; digitIndex < 4; digitIndex++) {
      fractionalMinutes *= 10;
      if (isdigit((unsigned char) *remainingString))
        fractionalMinutes += *remainingString++ - '0';
    }
  }
  // TODO return degrees * 10000000UL + (minutes * 1000000UL + fractionalMinutes * 100UL) / 6;
  return degrees * 1000000UL + (minutes * 100000UL + fractionalMinutes * 10UL) / 6;
}

static constexpr uint32_t GPS_SCAN_TICKS = 120;  // 1.2 seconds per baud
static constexpr uint32_t GPS_NMEA_CONFIRM_TICKS = 200;
static constexpr uint32_t GPS_LOST_TICKS = 500;
static uint32_t gpsScanTick;
static uint32_t gpsLastFrameTick;
static uint32_t gpsFirstNmeaTick;
static bool gpsSawNmea;
static uint8_t gpsNextBaud;

static void gpsBeginScan(uint32_t now)
{
  gpsProtocol = GPS_PROTOCOL_AUTO;
  gpsScanTick = now;
  gpsSawNmea = false;
  hasNavSat = false;
  gpsUbxReset();
}

static void gpsChangeBaudrate(uint32_t now)
{
  static constexpr uint32_t rates[] = {9600, 115200, 57600, 19200, 38400};
  const auto setBaudrate = gpsSerialDrv->setBaudrate;
  if (setBaudrate) {
    const auto getBaudrate = gpsSerialDrv->getBaudrate;
    const uint32_t current = getBaudrate ? getBaudrate(gpsSerialCtx) : 0;
    uint32_t candidate = rates[gpsNextBaud];
    gpsNextBaud = (gpsNextBaud + 1) % (sizeof(rates) / sizeof(rates[0]));
    // Some UART drivers report the actual, rounded hardware rate.
    if (current >= candidate * 99 / 100 && current <= candidate * 101 / 100) {
      candidate = rates[gpsNextBaud];
      gpsNextBaud = (gpsNextBaud + 1) % (sizeof(rates) / sizeof(rates[0]));
    }
    setBaudrate(gpsSerialCtx, candidate);
    if (gpsSerialDrv->clearRxBuffer) gpsSerialDrv->clearRxBuffer(gpsSerialCtx);
  }
  gpsBeginScan(now);
}

void gpsNewData(uint8_t c)
{
  const auto now = get_tmr10ms();
  switch (gpsProtocol) {
    case GPS_PROTOCOL_AUTO: {
      // Feed both decoders during detection so a mixed stream can lock to UBX.
      const bool nmea = gpsNewFrameNMEA(c);
      if (gpsNewFrameUBX(c)) {
        gpsProtocol = GPS_PROTOCOL_UBX;
        gpsLastFrameTick = now;
      } else if (nmea) {
        if (!gpsSawNmea || now - gpsLastFrameTick >= GPS_SCAN_TICKS) {
          gpsSawNmea = true;
          gpsFirstNmeaTick = now;
        }
        gpsLastFrameTick = now;
        if (now - gpsFirstNmeaTick >= GPS_NMEA_CONFIRM_TICKS)
          gpsProtocol = GPS_PROTOCOL_NMEA;
      }
      break;
    }
    case GPS_PROTOCOL_NMEA:
      if (gpsNewFrameUBX(c)) {
        gpsProtocol = GPS_PROTOCOL_UBX;
        gpsLastFrameTick = now;
      } else if (gpsNewFrameNMEA(c)) {
        gpsLastFrameTick = now;
      }
      break;
    case GPS_PROTOCOL_UBX:
      if (gpsNewFrameUBX(c)) gpsLastFrameTick = now;
      break;
  }
}

#if defined(DEBUG)
uint8_t gpsTraceEnabled = false;
#endif

void gpsSetSerialDriver(void* ctx, const etx_serial_driver_t* drv, int protocol)
{
  gpsSerialCtx = ctx;
  gpsSerialDrv = drv;
  gpsNextBaud = 0;
  gpsBeginScan(get_tmr10ms());
  gpsProtocol = protocol;
  gpsLastFrameTick = gpsScanTick;
}

void gpsWakeup()
{
  if (!gpsSerialDrv) return;

  auto _getByte = gpsSerialDrv->getByte;
  if (!_getByte) return;

  static tmr10ms_t time = get_tmr10ms();
  uint8_t byte;
  while (_getByte(gpsSerialCtx, &byte) > 0) {
#if defined(DEBUG)
    if (gpsTraceEnabled) {
      dbgSerialPutc(byte);
    }
#endif
    gpsNewData(byte);
  }

  const auto now = get_tmr10ms();
  if (gpsProtocol == GPS_PROTOCOL_AUTO) {
    if (now - gpsScanTick >= GPS_SCAN_TICKS &&
        (!gpsSawNmea || now - gpsLastFrameTick >= GPS_SCAN_TICKS)) {
      gpsChangeBaudrate(now);
    }
  } else if (now - gpsLastFrameTick >= GPS_LOST_TICKS) {
    // Give the last known baud one full scan interval before switching.
    gpsBeginScan(now);
  }

  gpsUbxWakeup(gpsProtocol != GPS_PROTOCOL_UBX);
}

void gpsSendFrame(const char * frame)
{
  switch (gpsProtocol) {
    case GPS_PROTOCOL_NMEA:
      gpsSendFrameNMEA(frame);
      break;
  }
}
