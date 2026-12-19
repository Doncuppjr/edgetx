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

#include "edgetx.h"

uint8_t gvarDisplayTimer = 0;
uint8_t gvarLastChanged = 0;

int16_t gvarMinimum(unsigned gv)
{
  return GVAR_MIN + g_model.gvars[gv].min;
}

int16_t gvarMaximum(unsigned gv)
{
  return GVAR_MAX - g_model.gvars[gv].max;
}

int gvarReferenceMode(unsigned gv, unsigned fm)
{
  if (fm == 0) return -1;
  const int value = GVAR_VALUE(gv, fm);
  if (value <= GVAR_MAX) return -1;
  int parent = value - GVAR_MAX - 1;
  if (parent >= int(fm)) ++parent;
  return parent;
}

bool isGVarReferenceAvailable(unsigned gv, unsigned fm, unsigned parent)
{
  if (gv >= MAX_GVARS || fm == 0 || fm >= MAX_FLIGHT_MODES) return false;
  for (unsigned depth = 0; depth < MAX_FLIGHT_MODES; ++depth) {
    if (parent == fm || parent >= MAX_FLIGHT_MODES) return false;
    const int next = gvarReferenceMode(gv, parent);
    if (next < 0) return true;
    parent = next;
  }
  return false;
}

bool setGVarReference(unsigned gv, unsigned fm, int parent)
{
  if (gv >= MAX_GVARS || fm >= MAX_FLIGHT_MODES || parent < -1) return false;
  if (parent >= 0 && !isGVarReferenceAvailable(gv, fm, parent)) return false;
  const int oldParent = gvarReferenceMode(gv, fm);
  if (oldParent == parent) return true;
  GVAR_VALUE(gv, fm) = parent < 0 ? limit(gvarMinimum(gv), getGVarValue(gv, fm), gvarMaximum(gv))
                   : GVAR_MAX + 1 + parent - (unsigned(parent) > fm ? 1 : 0);
  storageDirty(EE_MODEL);
  return true;
}

uint8_t getGVarFlightMode(uint8_t fm, uint8_t gv)
{
  for (unsigned depth = 0; depth < MAX_FLIGHT_MODES && fm < MAX_FLIGHT_MODES; ++depth) {
    const int parent = gvarReferenceMode(gv, fm);
    if (parent < 0) return fm;
    if (parent >= MAX_FLIGHT_MODES) break;
    fm = parent;
  }
  return 0;
}

int16_t getGVarValue(int8_t gv, int8_t fm)
{
  int8_t mul = 1;
  if (gv < 0) {
    gv = -1-gv;
    mul = -1;
  }
  return GVAR_VALUE(gv, getGVarFlightMode(fm, gv)) * mul;
}

int32_t getGVarValuePrec1(int8_t gv, int8_t fm)
{
  int8_t idx = (gv >= 0 ? gv : -gv - 1);
  int8_t mul = (g_model.gvars[idx].prec == 0 ? 10 : 1); // explicit cast to `int` needed, othervise gv is promoted to double!
  if (gv < 0) {
    mul = -mul;
  }
  return GVAR_VALUE(idx, getGVarFlightMode(fm, idx)) * mul;
}

void setGVarValue(uint8_t gv, int16_t value, int8_t fm)
{
  fm = getGVarFlightMode(fm, gv);
  if (GVAR_VALUE(gv, fm) != value) {
    GVAR_VALUE(gv, fm) = value;
    storageDirty(EE_MODEL);
    if (g_model.gvars[gv].popup) {
      gvarLastChanged = gv;
      gvarDisplayTimer = GVAR_DISPLAY_TIME;
    }
  }
}

int16_t getGVarFieldValue(int16_t val, int16_t min, int16_t max, int8_t fm)
{
  if (GV_IS_GV_VALUE(val)) {
    int8_t gv = GV_INDEX_FROM_VALUE(val);
    val = getGVarValue(gv, fm);
  }
  return limit(min, val, max);
}

int32_t getGVarFieldValuePrec1(int16_t val, int16_t min, int16_t max, int8_t fm)
{
  if (GV_IS_GV_VALUE(val)) {
    int8_t gv = GV_INDEX_FROM_VALUE(val);
    val = getGVarValuePrec1(gv, fm);
  }
  else {
    val *= 10;
  }
  return limit<int>(min*10, val, max*10);
}

void getGVarIncDecRange(int16_t & valMin, int16_t & valMax)
{
  int16_t rng = abs(valMax - valMin);
  valMin = -rng;
  valMax = rng;
}
