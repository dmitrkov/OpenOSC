#include "openosc/platform/stack_depth.hpp"
#include "openosc/platform/stack_guard.hpp"

#if defined(OPENOSC_APPLICATION) && (defined(__arm__) || defined(__thumb__))
extern "C" uint32_t _ebss; // application.ld: the end of .bss, where StackGuard's words begin.
#endif

namespace openosc {
namespace {
volatile uint32_t *lowest = nullptr;
size_t count = 0;
} // namespace
void StackDepth::paint(volatile uint32_t *from, volatile uint32_t *to) {
    lowest = from;
    count = to > from ? size_t(to - from) : 0;
    for (size_t i = 0; i < count; ++i) lowest[i] = Pattern;
}
#if defined(OPENOSC_APPLICATION) && (defined(__arm__) || defined(__thumb__))
// 256 bytes below this frame stay unpainted: its own words and the calls it makes.
[[gnu::noinline]] void StackDepth::paint() {
    volatile uint32_t here = 0;
    paint(&_ebss + StackGuard::Words, &here - 64);
}
#endif
size_t StackDepth::painted() { return count; }
size_t StackDepth::untouched() {
    size_t words = 0;
    while (words < count && lowest[words] == Pattern) ++words;
    return words;
}
} // namespace openosc
