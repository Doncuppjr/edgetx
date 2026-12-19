/*
 * Copyright (C) EdgeTX
 * SPDX-License-Identifier: GPL-2.0-only
 */
#pragma once

uint8_t rioModelFilesCommand(const uint8_t (&request)[7], uint8_t* reply,
                             tmr10ms_t now, bool modelLive);
void rioModelFilesTick(tmr10ms_t now);
