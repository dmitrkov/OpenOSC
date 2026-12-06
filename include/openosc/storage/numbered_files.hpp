#pragma once
#include <cstdint>

namespace openosc::storage {
// The files the instrument numbers: "<prefix><5 digits>" then '.' (an extension, .TMP while written) or
// '-' (a screenshot's pixel CRC, #105). A new one takes the highest number in its folder plus one, after
// LastFileNumber the first free one again (fork #29: a number does not come back after a delete).
inline constexpr uint32_t LastFileNumber = 99999;
// The number in `name` for `prefix` (letters compared without case), or 0. No FatFs: the Wireless Module
// reads the same names (fork #29).
inline uint32_t fileNumber(const char *name, const char *prefix) {
    const auto upper = [](char c) { return c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c; };
    unsigned i = 0;
    for (; prefix[i]; ++i)
        if (upper(name[i]) != upper(prefix[i])) return 0;
    uint32_t value = 0;
    for (const unsigned end = i + 5; i < end; ++i) {
        if (name[i] < '0' || name[i] > '9') return 0;
        value = value * 10 + uint32_t(name[i] - '0');
    }
    return name[i] == '.' || name[i] == '-' ? value : 0;
}
// The highest fileNumber of the files in `directory` (0: none); false when the folder cannot be read.
bool highestFileNumber(const char *directory, const char *prefix, uint32_t &highest);
// A writer published `path` under its final name. The count of those the Wireless Module sends
// (companion::uploadable) tells the instrument when to wake it (fork #29).
void published(const char *path);
uint32_t publishedCount();
} // namespace openosc::storage
