#pragma once
#include "openosc/storage/sector_buffer.hpp"

namespace openosc {
// One file's whole-sector writes (storage::SectorBuffer, NOR wear, fork #26) in 4 KiB the user interface
// can spare (GuiHeap::spare) from take() to release(): no static RAM is left for them. Not spared: each
// write goes to FatFs as it comes (storage::writeLinked), as before. Main loop only (the LVGL heap).
// Its owner calls release() (no destructor: static ones need none registered at exit).
class SpareSector {
public:
    SpareSector() = default;
    SpareSector(const SpareSector &) = delete;
    SpareSector &operator=(const SpareSector &) = delete;
    void take();    // For a new file, written from its start.
    void release(); // The 4 KiB back; what it held and was not flushed is dropped.
    void clear() { buffer_.clear(); } // Drops what it holds (a file about to be deleted).
    FRESULT write(FIL &file, const void *data, UINT bytes, UINT &written);
    FRESULT sync(FIL &file);  // As f_sync; FR_DENIED: the volume is full.
    FRESULT flush(FIL &file); // Before the file's last f_sync or f_close; FR_DENIED: the volume is full.

private:
    uint8_t *data_ = nullptr;
    storage::SectorBuffer buffer_{nullptr};
};
} // namespace openosc
