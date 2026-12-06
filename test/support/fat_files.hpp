#pragma once
// Whole files on the mounted FatFs volume, for the tests of either disk (ram_disk.hpp, nor_stack.hpp).
#include "ff.h"
#include <cstdint>
#include <vector>

namespace test {
inline bool writeFile(const char* path, const void* data, UINT size) {
    FIL file;
    UINT written = 0;
    const bool ok = f_open(&file, path, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK
        && f_write(&file, data, size, &written) == FR_OK && written == size;
    return f_close(&file) == FR_OK && ok;
}
inline bool readFile(const char* path, std::vector<uint8_t>& data) {
    FIL file;
    if (f_open(&file, path, FA_READ) != FR_OK) return false;
    data.resize(f_size(&file));
    UINT read = 0;
    const bool ok = f_read(&file, data.data(), UINT(data.size()), &read) == FR_OK && read == data.size();
    return f_close(&file) == FR_OK && ok;
}
} // namespace test
