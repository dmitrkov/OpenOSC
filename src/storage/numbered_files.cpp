#include "openosc/storage/numbered_files.hpp"
#include "ff.h"

namespace openosc::storage {
uint32_t fileNumber(const char *name, const char *prefix) {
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
bool highestFileNumber(const char *directory, const char *prefix, uint32_t &highest) {
    highest = 0;
    DIR folder{};
    if (f_opendir(&folder, directory) != FR_OK) return false;
    FILINFO info{};
    FRESULT result;
    while ((result = f_readdir(&folder, &info)) == FR_OK && info.fname[0]) {
        if (info.fattrib & AM_DIR) continue;
        const uint32_t value = fileNumber(info.fname, prefix);
        if (value > highest) highest = value;
    }
    return f_closedir(&folder) == FR_OK && result == FR_OK;
}
} // namespace openosc::storage
