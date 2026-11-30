/*
 * Copyright (C) EdgeTX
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

#pragma once

#include <inttypes.h>

bool gpsNewFrameUBX(uint8_t c);
void gpsUbxReset();
#if defined(PCBTX15)
void gpsUbxResetParser();
bool gpsUbxSetBaud(uint32_t baud);
bool gpsUbxPollBaud();
#endif
void gpsUbxWakeup(bool detecting);

// Optional u-blox configuration. Changes affect receiver RAM only.
// Return false if the UBX protocol/serial driver is not active.
bool gpsUbxSetRate(uint8_t hz);
bool gpsUbxSetConstellation(uint32_t key, bool enabled);
