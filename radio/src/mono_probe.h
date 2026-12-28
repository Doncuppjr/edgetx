#pragma once
#include <atomic>
#include <stdint.h>
#include "timers_driver.h"

// One menus-task producer. The higher-priority mixer only writes its own
// counters while Running. CLI reads completed windows outside the timed path.
namespace mono {
constexpr unsigned count = 128;
enum State { Idle, Start, Compare, Tiles, Running, Done, Fonts };
#ifdef F4_TILES
extern bool tiles;
extern uint32_t results[count][4];
#endif
struct Frame {
  uint32_t begin, system, gui, wait, draw, lcd, total, home, changed, pages, sent;
};
struct Mix {
  uint32_t last, samples, sum, low, high, over15, over2, over3, over5, work, peak, near10, near50;
};
extern std::atomic<State> state;
extern Frame frames[count];
extern Frame* current;
extern Mix mix;
void begin();
void finish();
void compare(const uint8_t* buf);
inline void mixer(uint32_t start, uint32_t duration)
{
  auto mode = state.load();
  if (mode != Running && mode != Fonts) return;
  if (mix.samples) {
    auto dt = start - mix.last;
    mix.near10 += dt >= 990 && dt <= 1010;
    mix.near50 += dt >= 950 && dt <= 1050;
    mix.sum += dt;
    if (dt < mix.low) mix.low = dt;
    if (dt > mix.high) mix.high = dt;
    mix.over15 += dt > 1500;
    mix.over2 += dt > 2000;
    mix.over3 += dt > 3000;
    mix.over5 += dt > 5000;
  }
  mix.samples++;
  mix.last = start;
  mix.work += duration;
  if (duration > mix.peak) mix.peak = duration;
}
}
