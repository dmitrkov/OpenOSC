#pragma once
#include <cstdint>

namespace openosc::storage {
// The files the instrument numbers: "<prefix><5 digits>" then '.' (an extension, .TMP while written) or
// '-' (a screenshot's pixel CRC, #105). A new one takes the highest number in its folder plus one, after
// LastFileNumber the first free one again (fork #29: a number does not come back after a delete).
inline constexpr uint32_t LastFileNumber = 99999;
// The number in `name` for `prefix` (letters compared without case), or 0.
uint32_t fileNumber(const char *name, const char *prefix);
// The highest fileNumber of the files in `directory` (0: none); false when the folder cannot be read.
bool highestFileNumber(const char *directory, const char *prefix, uint32_t &highest);
} // namespace openosc::storage
