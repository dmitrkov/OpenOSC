#include "openosc/platform/watchdog.hpp"
#include <cstddef>

// Neither image has a C heap: the application allocates from LVGL's pool only, Recovery from nothing.
// newlib's printf (and, in the application, libstdc++'s operator delete) still links malloc, which nothing
// calls, and malloc asks _sbrk for memory. libnosys's _sbrk hands out what follows the linker's `end` with no
// limit: in the application the first address past SRAM4, where a first malloc was a bus fault that told
// nothing (fork #46); in Recovery the DTCM under the stack, where the two would have met unnoticed (fork #61).
// This one takes its place and ends the run with a record; neither linker script has an `end` for another
// to start from (scripts/test_no_heap.py).
extern "C" [[gnu::used]] void *_sbrk(ptrdiff_t) { openosc::Watchdog::fatal(openosc::Watchdog::HeapFailure); }
