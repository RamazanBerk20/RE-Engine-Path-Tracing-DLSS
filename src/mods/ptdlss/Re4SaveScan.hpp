#pragma once

#include <string>

namespace ptdlss {
// Resident Evil 4 only. At boot the game decrypts every save file to list the saves, block by block, and for
// every 4 KiB block it repeats the same handful of modular exponentiations: thousands of identical ones per
// file, a few seconds per save. This remembers their results. The function is a pure calculation, so the
// game gets the same bytes back, only sooner; the save files themselves are never touched.
//
// Called at process start, before the game's save service has begun. Does nothing in the other games.
void install_re4_save_scan_cache();

// One line about what the cache did since the last call, or empty when nothing happened.
std::string take_re4_save_scan_report();
} // namespace ptdlss
