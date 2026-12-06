#pragma once
#include <cstddef>
#include <cstdint>

namespace openosc {
// How deep the application's stack has gone (fork; SYSTem:STACk?). At start the free stack between the
// guard (StackGuard, above .bss) and the caller's frame is painted with Pattern; the words still holding it,
// counted from the guard up, were never reached since. A Scope screenshot, AUTO or mode change that came
// within 0.4 KiB of the guard reset 0.23.18-dk.5 (fork #12): the margin is now measured on the instrument.
class StackDepth {
public:
    static constexpr uint32_t Pattern = 0xa5c3e1f7u;
    // [from, to): the lowest word the stack may reach and the first it already holds.
    static void paint(volatile uint32_t *from, volatile uint32_t *to);
    static void paint(); // The application on the MCU only: above the guard, up to below the caller's frame.
    static size_t painted();   // Words painted.
    static size_t untouched(); // Of them, from the lowest up, those the stack never came down to.
};
} // namespace openosc
