#pragma once
#include "ff.h"
#include <cstdint>

namespace openosc::storage {
// Appends to a file written from its start (a .TMP on its way) in whole aligned 4 KiB only. FatFs keeps
// one sector window for the FAT and every file (FF_FS_TINY): a write that ends inside a sector leaves the
// data in the window, so the next cluster's FAT entry is written at once (ff.c, "growing edge") and the
// window then writes the data sector; two files in turn push each other's sector out. Whole aligned
// sectors go to the disk directly and leave the FAT entry in the window until f_sync (fork #26): the
// first FAT sector is not rewritten for every 4 KiB of the file.
class SectorBuffer {
public:
    static constexpr UINT Bytes = 4096; // The NOR erase block: whole sectors on a 512 B or 4 KiB volume.
    explicit SectorBuffer(uint8_t* data) : data_(data) {}
    bool enabled() const { return data_ != nullptr; }
    void clear() { used_ = 0; }
    UINT pending() const { return used_; }
    // `written` short of `bytes`: the volume is full.
    FRESULT write(FIL& file, const void* data, UINT bytes, UINT& written);
    // The bytes so far in the file and its size in the directory (f_sync). The tail stays here and the
    // file position goes back to its sector's start: the next whole sector rewrites it in place.
    // FR_DENIED: the volume is full.
    FRESULT sync(FIL& file);
    // The tail to the file, nothing kept: before the file's last f_sync or f_close.
    FRESULT flush(FIL& file);

private:
    uint8_t* data_;
    UINT used_ = 0;
};
} // namespace openosc::storage
