#include "openosc/data/memory.hpp"
#include "lvgl.h"

namespace openosc {
bool GuiHeap::read(MemorySnapshot &output) {
    if (!lv_is_initialized()) return false;
    lv_mem_monitor_t monitor;
    lv_mem_monitor(&monitor);
    if (!monitor.total_size || monitor.free_size > monitor.total_size) return false;
    output.total = uint32_t(monitor.total_size);
    output.free = uint32_t(monitor.free_size);
    output.used = uint32_t(monitor.total_size - monitor.free_size);
    output.peak = uint32_t(monitor.max_used);
    output.largestFree = uint32_t(monitor.free_biggest_size);
    output.fragmentationPct = monitor.frag_pct;
    return true;
}
void *GuiHeap::spare(uint32_t bytes) {
    MemorySnapshot heap;
    if (!read(heap) || heap.largestFree < bytes || heap.free < bytes + SpareReserveBytes) return nullptr;
    return lv_malloc(bytes);
}
} // namespace openosc

#ifdef OPENOSC_APPLICATION
#include "openosc/platform/watchdog.hpp"
// LV_ASSERT_HANDLER (include/lv_conf.h, fork #42). LVGL's own handler spins: the watchdog then resets 4 s later
// with no record. Here the assertion's place is recorded with the heap it failed on (a failed allocation is
// the usual one), and the instrument restarts at once. Not inlined: the return address is the assertion's.
extern "C" __attribute__((noinline, noreturn)) void openosc_lv_assert(void) {
    openosc::Watchdog::assertion(reinterpret_cast<uintptr_t>(__builtin_return_address(0)), []() -> uint32_t {
        openosc::MemorySnapshot heap;
        if (!openosc::GuiHeap::read(heap)) return 0;
        const auto capped = [](uint32_t bytes) { return bytes < 0xffff ? bytes : 0xffffu; };
        return capped(heap.free) << 16 | capped(heap.largestFree);
    });
}
#endif
