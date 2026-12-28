// LVGL 9.6 software renderer. Inputs are relative to the destination
// buffer and the source pointer has already been advanced for clipping.
extern "C" void etx_panel_damage(void *buf, const lv_area_t *area)
{
  const lv_area_t whole = {0, 0, LCD_W - 1, LCD_H - 1};
  panelDamage(buf, area ? area : &whole);
}

extern "C" int etx_panel_copy(void *buf, const lv_area_t *area, const void *src)
{
  constexpr size_t pitch = LCD_W * sizeof(uint16_t);
  if (!trackDisplay || !src || area->x1 != 0 || area->x2 != LCD_W - 1 ||
      area->y1 < 0 || area->y2 < area->y1 || area->y2 >= LCD_H ||
      (buf != LCD_FIRST_FRAME_BUFFER && buf != LCD_SECOND_FRAME_BUFFER))
    return 0;

  const size_t offset = area->y1 * pitch;
  auto expected = static_cast<const uint8_t *>(src);
  const bool background = wallpaper && expected == static_cast<const uint8_t *>(wallpaper) + offset;
  if ((uintptr_t(src) & 3)) return 0;
  auto dst = static_cast<uint8_t *>(buf) + offset;
  const unsigned end = area->y2 + 1;
  const size_t bytes = (end - area->y1) * pitch;
#ifdef LIVE_RENDER_PROBE
  if (dmaProbeMode == 6 || (!background && dmaProbeMode == 1)) return 0;
  RP_SCOPE(75, nullptr);
  const auto start = rp_time();
#endif
  // Full-screen RGB565 canvases share the staged copy, never the clean
  // wallpaper bits. The caller already checked opacity, mask and stride.
  if (!background) {
    if (bytes != pitch * LCD_H || bytes % 32 ||
        (uintptr_t(src) < uintptr_t(dst) ? uintptr_t(dst) - uintptr_t(src)
                                         : uintptr_t(src) - uintptr_t(dst)) < bytes)
      return 0;
  }
  auto map = background ? panelMap(buf) : nullptr;
  [[maybe_unused]] size_t copied = bytes;
  if (map && area->y1 % tileHeight == 0 && (end == LCD_H || end % tileHeight == 0)) {
    copied = restoreTiles(map, dst, expected, area->y1, end);
  } else {
    // A partial tile must stay dirty until an entire tile is restored.
    panelDamage(buf, area);
    stagedCopy(dst, expected, bytes);
  }
#ifdef LIVE_RENDER_PROBE
  rp_count(59, rp_time() - start);
  rp_count(63, copied / 2);
  if (bytes == pitch * LCD_H) rp_count(65, 1);
  if (dmaProbeMode == 7) {
    rp_count(66, bytes / 2);
    rp_count(67, memcmp(dst, expected, bytes) != 0);
  }
#endif
  return 1;
}
