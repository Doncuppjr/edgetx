#include "elrs_probe.h"
#include "lib_file.h"
namespace elrsTest
{
static StandaloneLuaWindow* owned;
void loaded(const char* path)
{
  // Identify the actual load target before the optional .luac generation.
  code = path[strlen(path) - 1] == 'c' || path[strlen(path) - 1] == 'C';
  static FIL file;
  static uint8_t buf[512] __attribute__((aligned(32)));
  if (f_open(&file, path, FA_READ) != FR_OK) return;
  unsigned crc = ~0u;
  UINT n;
  fileSize = 0;
  while (f_read(&file, buf, sizeof(buf), &n) == FR_OK && n) {
    fileSize += n;
    for (unsigned i = 0; i < n; i++) {
      crc ^= buf[i];
      for (int b = 0; b < 8; b++)
        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
  }
  checksum = ~crc;
  f_close(&file);
}
void ui()
{
  const unsigned op = request.load();
  if (op == 8 && !active) {
    syncs = fast = slow = other = 0;
    calls = errors = layout = discovery = reads = polls = blocked = pops =
        params = code = fileSize = checksum = 0;
    event = 0;
  }
  if (op == 1 && !active && !StandaloneLuaWindow::instance() &&
      Window::topWindow() == ViewMain::instance() &&
      etxChdir("/SCRIPTS/TOOLS") == FR_OK) {
    active = 1;
    luaExecStandalone("/SCRIPTS/TOOLS/elrs.lua");
    owned = StandaloneLuaWindow::instance();
    if (!owned) {
      ++errors;
      active = 0;
    } else
      layout = owned->useLvglLayout();
  }
  if (active && owned && Window::topWindow() == owned &&
      StandaloneLuaWindow::instance() == owned) {
    if (op == 2) event = EVT_ROTARY_RIGHT;
    if (op == 3) event = EVT_ROTARY_LEFT;
    if (op == 4) event = EVT_KEY_BREAK(KEY_EXIT);
    if (op == 5) event = EVT_KEY_LONG(KEY_EXIT);
  }
}
}  // namespace elrsTest
