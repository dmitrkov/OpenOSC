#include "openosc/screenshot/writer.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/fat_write.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/update/crc32.hpp"
#include <cstdio>

namespace openosc {
uint32_t ScreenshotWriter::number(const char* name) {
    const auto upper = [](char c) { return c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c; };
    if (upper(name[0]) != 'S' || upper(name[1]) != 'C' || upper(name[2]) != 'R') return 0;
    uint32_t value = 0;
    for (unsigned i = 3; i < 8; ++i) {
        if (name[i] < '0' || name[i] > '9') return 0;
        value = value * 10 + uint32_t(name[i] - '0');
    }
    return name[8] == '.' || name[8] == '-' ? value : 0;
}
bool ScreenshotWriter::highestNumber(uint32_t& highest) {
    DIR directory{};
    if (f_opendir(&directory, storage::Layout::Screenshots) != FR_OK) return false;
    FILINFO info{};
    FRESULT result;
    while ((result = f_readdir(&directory, &info)) == FR_OK && info.fname[0]) {
        if (info.fattrib & AM_DIR) continue;
        const uint32_t value = number(info.fname);
        if (value > highest) highest = value;
    }
    return f_closedir(&directory) == FR_OK && result == FR_OK;
}
bool ScreenshotWriter::fail(const char* message) {
    image_.cancel();
    if (open_) {
        f_close(&file_);
        f_unlink(temporary_);
    }
    open_ = false; complete_ = false; error_ = message;
    return false;
}
bool ScreenshotWriter::start(const uint16_t* frame, scope::AcquisitionArena &arena) {
    if (open_) return false;
    complete_ = false; error_ = nullptr;
    constexpr uint32_t Reserve=8192;
    if (!frame || !fs_.mounted() || !fs_.refreshFree()) return fail(tr(TextId::CsvStorageNotAvailable));
    if (fs_.freeBytes() <= Reserve) return fail(tr(TextId::CsvNotEnoughFreeSpace));
    bytesLeft_ = fs_.freeBytes()-Reserve;
    if (!image_.start(arena,frame)) return fail(tr(TextId::MsgScreenshotWorkspaceBusy2));
    FRESULT result = storage::ensureDirectory(storage::Layout::Screenshots);
    if (result != FR_OK) return fail(tr(TextId::MsgCannotCreateScreenshotsDirectory));
    // Start after the highest numbered entry when there is room. Include the pixel CRC in the
    // filename to distinguish new content under a reused sequence number on FAT without a clock (#105).
    uint32_t highest = 0;
    if (!highestNumber(highest)) return fail(tr(TextId::MsgCannotCheckScreenshotName));
    constexpr uint32_t LastId = 99999;
    if (highest < LastId && nextId_ <= highest) nextId_ = highest + 1;
    const unsigned long crc = Crc32::compute(frame, BmpImage::PixelBytes);
    for (uint32_t attempt = 0; attempt < LastId; ++attempt) {
        if (nextId_ > LastId) nextId_ = 1;
        const auto id = static_cast<unsigned long>(nextId_++);
        std::snprintf(final_, sizeof final_, "%s/SCR%05lu-%08lX.PNG", storage::Layout::Screenshots, id, crc);
        std::snprintf(temporary_, sizeof temporary_, "%s/SCR%05lu.TMP", storage::Layout::Screenshots, id);
        FILINFO info{};
        result = f_stat(final_, &info);
        if (result == FR_OK) continue; // Never over an existing image.
        if (result != FR_NO_FILE) return fail(tr(TextId::MsgCannotCheckScreenshotName));
        result = f_open(&file_, temporary_, FA_WRITE | FA_CREATE_NEW);
        if (result == FR_EXIST) continue;
        if (result != FR_OK) return fail(tr(TextId::MsgCannotCreateScreenshotFile));
        open_ = true;
        return true;
    }
    return fail(tr(TextId::MsgScreenshotNameLimitReached));
}
void ScreenshotWriter::cancel() {
    if (open_) fail(tr(TextId::MsgScreenshotCancelled));
}
void ScreenshotWriter::service() {
    if (!open_) return;
    size_t chunk=0;
    if (!image_.service(buffer_,sizeof buffer_,chunk)) { fail(tr(TextId::MsgPngEncodingFailed)); return; }
    if (chunk>bytesLeft_) { fail(tr(TextId::CsvNotEnoughFreeSpace)); return; }
    if (chunk) {
        UINT written=0;
        if (storage::writeLinked(file_,buffer_,chunk,written)!=FR_OK) { fail(tr(TextId::MsgScreenshotWriteFailed)); return; }
        if (written!=chunk) { fail(tr(TextId::CsvNotEnoughFreeSpace)); return; }
        bytesLeft_-=written;
    }
    if (!image_.complete()) return;
    const FRESULT synced = f_sync(&file_), closed = f_close(&file_);
    open_ = false;
    if (synced != FR_OK || closed != FR_OK) {
        f_unlink(temporary_);
        fail(tr(TextId::MsgScreenshotSyncFailed));
        return;
    }
    if (f_rename(temporary_, final_) != FR_OK) {
        f_unlink(temporary_);
        fail(tr(TextId::MsgScreenshotFinalizeFailed));
        return;
    }
    complete_ = true;
}
}
