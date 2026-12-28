// EdgeTX immediate-mode text on synchronous direct RGB565 displays.
// Entries hold both sides of the blend so transparent text is never copied
// across a changed background. No LVGL object or draw-task pointers retained.
#include "../panel_damage.h"
extern pixel_t LCD_FIRST_FRAME_BUFFER[], LCD_SECOND_FRAME_BUFFER[];
namespace widgetText
{
constexpr unsigned slots = 64, capacity = 2048;
struct Entry {
  const lv_font_t* font;
  int x, y;
  LcdFlags flags;
  lv_point_t size;
  lv_area_t clip, ink;
  uint16_t* data;
  char text[24];
};
static Entry entries[slots];
// Pack variable-width labels into internal RAM. Each bank wraps as a unit.
// No external-memory to external-memory copies on the hit path.
alignas(32) static uint16_t primary[65536];
static uint16_t secondary[32768] __attribute__((section(".dram"), aligned(32)));
static unsigned used, bank;
static uint16_t* reserve(unsigned words)
{
  if (used + words > (bank ? 32768u : 65536u)) {
    bank ^= 1;
    used = 0;
    auto first = bank ? secondary : primary;
    auto end = first + (bank ? 32768 : 65536);
    for (auto& e : entries)
      if (e.font && uintptr_t(e.data) >= uintptr_t(first) &&
          uintptr_t(e.data) < uintptr_t(end))
        e.font = nullptr;
  }
  auto ptr = (bank ? secondary : primary) + used;
  used += words;
  return ptr;
}
static uint16_t scratch[capacity] __attribute__((aligned(32)));
static unsigned hand;
static bool recording, safe;
static lv_area_t bounds;
static unsigned mode = 1, hits, misses, bad, clipped;
static bool contains(const lv_area_t& a, const lv_area_t& b)
{
  return a.x1 <= b.x1 && a.y1 <= b.y1 && a.x2 >= b.x2 && a.y2 >= b.y2;
}
void damage(const lv_area_t& area)
{
  if (recording && !contains(bounds, area)) safe = false;
}
void reset()
{
  for (auto& e : entries) e.font = nullptr;
  used = bank = hand = 0;
}
void start(unsigned m)
{
  mode = m;
  hits = misses = bad = clipped = 0;
  reset();
}
void report(uint32_t* out)
{
  out[0] = hits;
  out[1] = misses;
  out[2] = bad;
  out[3] = clipped;
  out[4] = bank;
  out[5] = used;
}
static void transfer(uint16_t* screen, const lv_area_t& a,
                     uint16_t* p = scratch)
{
  unsigned w = lv_area_get_width(&a);

  for (int y = a.y1; y <= a.y2; ++y, p += w) {
    auto line = screen + y * LCD_W + a.x1;
    memcpy(p, line, w * 2);
  }
}
// Only pixels which actually changed need to be restored or marked dirty.
// Recheck the whole original background even when the ink bounds are small.
static lv_area_t changedBounds(const lv_area_t& a, const uint16_t* before,
                               const uint16_t* after)
{
  lv_area_t ink{a.x2 + 1, a.y2 + 1, a.x1 - 1, a.y1 - 1};
  for (int y = a.y1; y <= a.y2; ++y) {
    for (int x = a.x1; x <= a.x2; ++x) {
      if (*before++ == *after++) continue;
      if (x < ink.x1) ink.x1 = x;
      if (x > ink.x2) ink.x2 = x;
      if (y < ink.y1) ink.y1 = y;
      ink.y2 = y;
    }
  }
  return ink;
}
static void replay(uint16_t* screen, const lv_area_t& a, const Entry& e,
                   const uint16_t* after)
{
  const auto& r = e.ink;
  if (r.y2 < r.y1) return;
  unsigned stride = lv_area_get_width(&a);
  after += (r.y1 - a.y1) * stride + r.x1 - a.x1;
  for (int y = r.y1; y <= r.y2; ++y) {
    memcpy(screen + y * LCD_W + r.x1, after, lv_area_get_width(&r) * 2);
    if (y < r.y2) after += stride;
  }
  panelDamage(screen, &r);
}
static bool draw(lv_draw_ctx_t* layer, lv_draw_label_dsc_t& d, const char* text,
                 int x, int y, LcdFlags flags, lv_point_t& size)
{
#ifdef ETX_LV96
  if (!layer) return false;
  const auto& clip = layer->_clip_area;
  if (!mode || !layer || layer->parent || layer->draw_task_head || recording ||
      (flags & (CENTERED | RIGHT)) || !*text || !layer->draw_buf ||
      layer->buf_area.x1 || layer->buf_area.y1 ||
      layer->draw_buf->header.stride != LCD_W * 2 ||
      layer->color_format != LV_COLOR_FORMAT_RGB565)
    return false;
  void* base = layer->draw_buf->data;
#else
  if (!mode || !layer || recording || !layer->clip_area || !layer->buf_area ||
      layer->buf_area->x1 || layer->buf_area->y1 ||
      lv_area_get_width(layer->buf_area) != LCD_W ||
      (flags & (CENTERED | RIGHT)) || !*text) return false;
  const auto& clip = *layer->clip_area;
  void* base = layer->buf;
#endif
  if (base != LCD_FIRST_FRAME_BUFFER && base != LCD_SECOND_FRAME_BUFFER)
    return false;
  auto screen = static_cast<uint16_t*>(base);
  unsigned len = 0;
  for (; text[len]; ++len)
    if (len >= sizeof(Entry::text) - 1 || text[len] < ' ' || text[len] > '~')
      return false;
  unsigned i = 0;
  for (; i < slots; ++i) {
    auto& e = entries[i];
    if (e.font == d.font && e.x == x && e.y == y && e.flags == flags &&
        contains(e.clip, clip) &&
        contains(clip, e.clip) && !strcmp(e.text, text))
      break;
  }
  if (i == slots) {
    lv_txt_get_size(&size, text, d.font, d.letter_space, d.line_space,
                    LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  } else
    size = entries[i].size;
  if (size.x <= 0 || size.y <= 0) return false;
  lv_area_t coords{x, y, x + size.x - 1, y + size.y - 1};
  lv_area_t visible;
  if (!_lv_area_intersect(&visible, &coords, &clip)) {
    ++clipped;
    return true;
  }
  // A partial invalidation must never expand the damage or poison a full entry.
  lv_area_t screenArea{0, 0, LCD_W - 1, LCD_H - 1};
  lv_area_t a{(x - 2) & ~1, y - 1, (coords.x2 + 2) | 1, coords.y2 + 1};
  lv_area_t padded = a;
  if (!_lv_area_intersect(&a, &padded, &clip) ||
      !contains(screenArea, a) ||
      (unsigned)lv_area_get_width(&a) * lv_area_get_height(&a) > capacity)
    return false;
  unsigned bytes = 2 * lv_area_get_width(&a) * lv_area_get_height(&a);
  transfer(screen, a);
  if (i < slots && !memcmp(scratch, entries[i].data, bytes)) {
    ++hits;
    if (mode == 2) {
      lv_draw_label(layer, &d, &coords, text, nullptr);
      transfer(screen, a);
      // Recreate the hit path over the original pixels and compare with the
      // reference. Restore the reference on failure.
      auto& e = entries[i];
      unsigned w = lv_area_get_width(&a);
      for (int y = a.y1; y <= a.y2; ++y)
        memcpy(screen + y * LCD_W + a.x1, e.data + (y - a.y1) * w, w * 2);
      replay(screen, a, e, e.data + bytes / 2);
      bool mismatch = false;
      for (int y = a.y1; y <= a.y2; ++y) {
        auto line = screen + y * LCD_W + a.x1;
        auto ref = scratch + (y - a.y1) * w;
        if (memcmp(line, ref, w * 2)) {
          mismatch = true;
          memcpy(line, ref, w * 2);
        }
      }
      if (mismatch) {
        ++bad;
        entries[i].font = nullptr;
      }
    } else {
      replay(screen, a, entries[i], entries[i].data + bytes / 2);
    }
    return true;
  }
  ++misses;
  if (i == slots) {
    i = hand++ % slots;
    entries[i].data = reserve(bytes);
  }
  auto& e = entries[i];
  e.font = nullptr;
  memcpy(entries[i].data, scratch, bytes);
  bounds = a;
  safe = true;
  recording = true;
  lv_draw_label(layer, &d, &coords, text, nullptr);
  recording = false;
#ifdef ETX_LV96
  if (layer->draw_task_head) safe = false;
#endif
  if (safe) {
    transfer(screen, a, e.data + bytes / 2);
    e = {d.font,
         x,
         y,
         flags,
         size,
         clip,
         changedBounds(a, e.data, e.data + bytes / 2),
         e.data,
         {}};
    memcpy(e.text, text, len + 1);
  }
  return true;
}
}  // namespace widgetText
