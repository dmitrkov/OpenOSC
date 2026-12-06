#include "openosc/storage/numbered_files.hpp"
#include "openosc/companion/upload_files.hpp"
#include "ff.h"

namespace openosc::storage {
namespace {
uint32_t sendable = 0;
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
void published(const char *path) {
    if (companion::uploadable(path)) ++sendable;
}
uint32_t publishedCount() { return sendable; }
} // namespace openosc::storage
