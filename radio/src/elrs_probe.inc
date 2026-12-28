#include "elrs_probe.h"
namespace elrsTest
{
std::atomic<unsigned> request{0}, syncs{0}, slow{0}, fast{0}, other{0};
unsigned active, calls, errors, layout, discovery, reads, polls, blocked, pops,
    params, code, fileSize, checksum;
int event;
static uint16_t frame[LCD_H * LCD_W]
    __attribute__((section(".sdram"), aligned(32)));
static bool frozen;
static unsigned snapshot[13];
static void tick()
{
  auto cmd = request.load();
  if (!cmd) return;
  if (cmd == 6) {
    auto p = displayed.load();
    if (p) {
      memcpy(frame, p, sizeof(frame));
      frozen = true;
    }
  } else if (cmd == 7)
    frozen = false;
  else
    ui();
  unsigned sample[] = {active,   calls,    errors,    layout, code,
                       fileSize, checksum, discovery, reads,  polls,
                       blocked,  pops,     params};
  memcpy(snapshot, sample, sizeof(sample));
  request.store(0);
}
static int cli(const char* op)
{
  const char* names[] = {"elrs",     "elrsopen", "elrsnext",
                         "elrsprev", "elrsexit", "elrsclose",
                         "elrssnap", "elrslive", "elrsreset"};
  unsigned i = 0;
  while (i < 9 && strcmp(op, names[i])) ++i;
  if (i == 9 || request.load()) return -1;
  {
    request.store(i ? i : 9);
    for (unsigned n = 0; n < 300 && request.load(); ++n)
      vTaskDelay(pdMS_TO_TICKS(10));
    if (request.load()) return -1;
  }
  cliSerialPrint("ELRS active=%u runs=%u errors=%u lvgl=%u frozen=%u",
                 snapshot[0], snapshot[1], snapshot[2], snapshot[3],
                 unsigned(frozen));
  cliSerialPrint("FILE bytecode=%u bytes=%u crc=%08x", snapshot[4], snapshot[5],
                 snapshot[6]);
  cliSerialPrint(
      "CRSF discover=%u reads=%u status=%u blocked=%u rx=%u params=%u",
      snapshot[7], snapshot[8], snapshot[9], snapshot[10], snapshot[11],
      snapshot[12]);
  cliSerialPrint("SYNC frames=%u us1000=%u us6666=%u other=%u", syncs.load(),
                 fast.load(), slow.load(), other.load());
  reportSync();
  return 0;
}
}  // namespace elrsTest
