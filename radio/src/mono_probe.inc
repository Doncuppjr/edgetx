// Included from main.cpp for the optional 128x64 SPI bench probe.
#include "mono_probe.h"
namespace mono {
std::atomic<State> state{Idle};
Frame frames[count] __DMA;
Frame* current;
Mix mix;
#ifdef F4_TILES
extern "C" uint32_t tile_us() { return timersGetUsTick(); }
extern "C" void tile_measure(unsigned, uint32_t*);
bool tiles;
uint32_t results[count][4] __DMA;
#endif
static bool diff;
static uint8_t previous[1024] __DMA;
void begin()
{
  auto request = state.load();
  if (request != Start && request != Compare && request != Tiles) return;
#ifdef F4_TILES
  tiles = request == Tiles;
#endif
  diff = request == Compare;
  current = frames;
  mix = {};
  mix.low = UINT32_MAX;
  state.store(Running);
}
void finish()
{
  if (!current) return;
#ifdef F4_TILES
  if (tiles) {
    unsigned index = current - frames;
    tile_measure(index, results[index]);
  }
#endif
  current->total = timersGetUsTick() - current->begin;
  if (++current == frames + count) {
    current = nullptr;
    state.store(Done);
  }
}
void compare(const uint8_t* buf)
{
  if (!diff) return;
  if (current == frames) { memcpy(previous, buf, sizeof(previous)); return; }
  for (unsigned p = 0; p < 8; ++p) {
    unsigned changes = 0;
    for (unsigned i = p*128; i < (p+1)*128; ++i)
      changes += previous[i] != buf[i];
    current->changed += changes;
    current->pages += changes != 0;
  }
  memcpy(previous, buf, sizeof(previous));
}
}
