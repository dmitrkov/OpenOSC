#include "openosc/platform/watchdog.hpp"
#include <cstddef>

// The application has no C heap: it allocates from LVGL's pool only. newlib's printf and libstdc++'s
// operator delete still link malloc, which nothing calls, and malloc asks _sbrk for memory. libnosys's
// _sbrk hands out what follows the linker's `end` with no limit, here the first address past SRAM4: a
// first malloc was a bus fault that told nothing (fork #46). This one takes its place and ends the run
// with a record; ld/application.ld has no `end` for another to start from (scripts/test_no_heap.py).
extern "C" [[gnu::used]] void *_sbrk(ptrdiff_t) { openosc::Watchdog::fatal(openosc::Watchdog::HeapFailure); }
