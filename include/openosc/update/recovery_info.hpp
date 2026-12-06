#pragma once
#include <cstdint>

namespace openosc {
// The version a Recovery carries in its image (fork #39): Marker, then its OPENOSC_VERSION NUL-terminated
// in VersionBytes (src/main.cpp, in a .bootstrap section ld/recovery_common.ld keeps in flash). The
// application reads it from the Recovery in flash; Recovery images before it carry none.
struct RecoveryInfo {
    static constexpr uint32_t Marker[4] = {0x5243534f, 0x53524556, 0x314e4f49, 0x8c3f61d5}; // "OSCRVERSION1"
    static constexpr unsigned VersionBytes = 32;
    struct Record {
        uint32_t marker[4];
        char version[VersionBytes];
    };
    // The first word at or after `from` of `words` (`count` of them) where `marker` starts; `count`: none.
    static uint32_t find(const volatile uint32_t *words, uint32_t count, const uint32_t (&marker)[4], uint32_t from = 0);
    // The version of the first record in `words` whose text is printable (no space, no quote) and
    // terminated; false (and an empty `version`): none.
    static bool version(const volatile uint32_t *words, uint32_t count, char (&version)[VersionBytes]);
};
} // namespace openosc
