#include "openosc/data/spare_sector.hpp"
#include "openosc/data/memory.hpp"
#include "openosc/storage/fat_write.hpp"
#include "lvgl.h"

namespace openosc {
void SpareSector::take() {
    release();
    data_ = static_cast<uint8_t *>(GuiHeap::spare(storage::SectorBuffer::Bytes));
    buffer_ = storage::SectorBuffer(data_);
}
void SpareSector::release() {
    lv_free(data_);
    data_ = nullptr;
    buffer_ = storage::SectorBuffer(nullptr);
}
FRESULT SpareSector::write(FIL &file, const void *data, UINT bytes, UINT &written) {
    return buffer_.enabled() ? buffer_.write(file, data, bytes, written) : storage::writeLinked(file, data, bytes, written);
}
FRESULT SpareSector::sync(FIL &file) { return buffer_.enabled() ? buffer_.sync(file) : f_sync(&file); }
FRESULT SpareSector::flush(FIL &file) { return buffer_.enabled() ? buffer_.flush(file) : FR_OK; }
} // namespace openosc
