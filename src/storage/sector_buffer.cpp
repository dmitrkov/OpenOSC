#include "openosc/storage/sector_buffer.hpp"
#include "openosc/storage/fat_write.hpp"
#include <cstring>

namespace openosc::storage {
FRESULT SectorBuffer::write(FIL& file, const void* data, UINT bytes, UINT& written) {
    written = 0;
    const auto* from = static_cast<const uint8_t*>(data);
    while (written < bytes) {
        const UINT room = Bytes - used_, count = bytes - written < room ? bytes - written : room;
        std::memcpy(data_ + used_, from + written, count);
        used_ += count;
        written += count;
        if (used_ < Bytes) break;
        UINT stored = 0; // The file position is at a sector start here (whole sectors so far, or a sync's seek).
        const FRESULT result = writeLinked(file, data_, Bytes, stored);
        if (result != FR_OK) return result;
        if (stored != Bytes) { // The volume is full: the file lost bytes, the writer fails (NoSpace).
            written = 0;
            return FR_OK;
        }
        used_ = 0;
    }
    return FR_OK;
}
FRESULT SectorBuffer::sync(FIL& file) {
    const FSIZE_t start = f_tell(&file);
    if (used_) {
        UINT stored = 0;
        const FRESULT result = writeLinked(file, data_, used_, stored);
        if (result != FR_OK) return result;
        if (stored != used_) return FR_DENIED;
    }
    const FRESULT synced = f_sync(&file);
    return synced != FR_OK || !used_ ? synced : f_lseek(&file, start);
}
FRESULT SectorBuffer::flush(FIL& file) {
    const UINT tail = used_;
    used_ = 0;
    if (!tail) return FR_OK;
    UINT stored = 0;
    const FRESULT result = writeLinked(file, data_, tail, stored);
    return result != FR_OK || stored == tail ? result : FR_DENIED;
}
} // namespace openosc::storage
