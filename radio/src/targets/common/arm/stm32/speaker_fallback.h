#pragma once

#include <stdint.h>

class SpeakerFallback
{
 public:
  bool speakerOff(uint32_t now, bool enabled, bool ready)
  {
    if (!enabled || ready) {
      active = enabled && ready;
      holding = false;
    } else if (active && !holding) {
      holding = true;
      lostAt = now;
    } else if (holding && now - lostAt >= 20000) {
      active = holding = false;
    }
    return active;
  }

 private:
  bool active = false;
  bool holding = false;
  uint32_t lostAt = 0;
};
