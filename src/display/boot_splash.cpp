#include "openosc/display/boot_splash.hpp"
#include "openosc/display/display.hpp"
#include "openosc/platform/board.hpp"
#include "boot_splash_images.hpp"

namespace openosc::boot_splash {
void draw(uint16_t *frame) {
    auto *cursor = Splash.commands;
    const auto *end = cursor + Splash.size;
    unsigned written = 0, nextService = 1024;
    while (cursor != end) {
        const uint8_t command = *cursor++;
        unsigned count = (command & 0x3f) + 1;
        if (command & 0x80) {
            while (count--) { frame[written] = frame[written - Display::Width]; ++written; }
        } else if (command & 0x40) {
            const auto color = Splash.colors[*cursor++];
            while (count--) frame[written++] = color;
        } else {
            while (count--) frame[written++] = Splash.colors[*cursor++];
        }
        if (written >= nextService) { Board::service(); nextService += 1024; }
    }
    __DSB();
}
} // namespace openosc::boot_splash
