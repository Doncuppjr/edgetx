#pragma once
#ifdef ETX_ELRS_PROBE
#include <atomic>
namespace elrsTest
{
extern std::atomic<unsigned> request;
extern unsigned active, calls, errors, layout, discovery, reads, polls, blocked,
    pops, params, code, fileSize, checksum;
extern std::atomic<unsigned> syncs, slow, fast, other;
extern int event;
void ui();
void loaded(const char* path);
}  // namespace elrsTest
#endif
