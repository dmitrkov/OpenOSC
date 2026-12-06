#include "openosc/application/firmware_upload.hpp"
#include "openosc/storage/fat_write.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/open_readers.hpp"
#include "openosc/settings/json_workspace.hpp"
#include "openosc/update/image_check.hpp"
#include "openosc/platform/watchdog.hpp"
#include "lvgl.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace openosc {
FIL FirmwareUpload::file_{};
namespace {
// The upload's whole sectors gather in the LVGL heap from the first block to end() (fork #26): no static
// RAM is left for a buffer of its own, and the JSON text workspace is the wireless link's DMA scratch.
// None free: the blocks go to FatFs as they come, as before.
uint8_t *sector = nullptr;
} // namespace
storage::SectorBuffer FirmwareUpload::sector_{nullptr};
void FirmwareUpload::release() {
    lv_free(sector);
    sector = nullptr;
    sector_ = storage::SectorBuffer(nullptr);
}
char FirmwareUpload::name_[NameBytes]{}, FirmwareUpload::temporary_[PathBytes]{}, FirmwareUpload::final_[PathBytes]{},
    FirmwareUpload::aside_[PathBytes]{};
void FirmwareUpload::cancel() {
    if (!open_) return;
    f_close(&file_); f_unlink(temporary_);
    release();
    open_ = abandoned_ = false; owner_ = nullptr;
}
bool FirmwareUpload::path(const char *name, char *out, size_t size, const char *suffix) {
    const int length = std::snprintf(out, size, "%s/%s%s", storage::Layout::Update, name, suffix);
    return length > 0 && size_t(length) < size;
}
bool FirmwareUpload::directory(const char *path) {
    FILINFO info{};
    return f_stat(path, &info) == FR_OK && (info.fattrib & AM_DIR);
}
int FirmwareUpload::write(const void *owner, const char *name, uint32_t offset, const uint8_t *data, size_t size) {
    service();
    if (!offset) {
        if (open_ && owner_ != owner) return -221;
        cancel();
        if (ImageFile::kind(name) == ImageFile::Kind::Unsupported) return -257; // Recovery installs .OSC and .BIN.
        if (!path(name, final_, sizeof final_) || !path(name, temporary_, sizeof temporary_, ".TMP") ||
            !path(name, aside_, sizeof aside_, ".OLD") || directory(final_)) return -257;
        if (f_open(&file_, temporary_, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return -200;
        open_ = true; owner_ = owner; written_ = 0; crc_ = Crc32(); std::strcpy(name_, name);
        sector = static_cast<uint8_t *>(lv_malloc(storage::SectorBuffer::Bytes));
        sector_ = storage::SectorBuffer(sector);
    } else if (!open_ || owner_ != owner || offset != written_ || std::strcmp(name, name_)) {
        if (open_ && owner_ == owner) cancel();
        return -222;
    }
    UINT done = 0;
    const FRESULT written = sector_.enabled() ? sector_.write(file_, data, UINT(size), done)
                                              : storage::writeLinked(file_, data, UINT(size), done);
    if (written != FR_OK || done != size) { cancel(); return -200; } // Also a full volume.
    crc_.update(data, size); written_ += uint32_t(size);
    return 0;
}
// The file is checked as Recovery checks a file before it flashes it (ImageCheck). The checker and its read
// buffer live in the JSON text workspace (SRAM4, free outside a JSON file operation), so neither takes stack
// or new RAM. file_ is free here (no upload open) and is used for the read.
int FirmwareUpload::check(const char *path, ImageFile::Kind kind) {
    JsonWorkspace::Text text;
    if (!text) return -200;
    void *space = text.data();
    size_t room = JsonWorkspace::Text::capacity();
    static_assert(JsonWorkspace::TextCapacity >= sizeof(ImageCheck) + alignof(ImageCheck) - 1 + 4096,
                  "the upload check takes its checker and a 4 KiB read buffer from the JSON text workspace");
    void *place = std::align(alignof(ImageCheck), sizeof(ImageCheck), space, room);
    if (!place) return -200;
    uint8_t *buffer = static_cast<uint8_t *>(place) + sizeof(ImageCheck);
    auto *checker = new (place) ImageCheck(buffer, room - sizeof(ImageCheck),
        [](void *, const char *, uint32_t, uint32_t) { Watchdog::progress(); });
    if (f_open(&file_, path, FA_READ) != FR_OK) return -200;
    const char *error = checker->file(file_, kind);
    const bool closed = f_close(&file_) == FR_OK;
    checker->~ImageCheck();
    return error ? -230 : closed ? 0 : -200; // -230: the file is not a whole image of this board.
}
int FirmwareUpload::end(const void *owner, uint32_t &bytes, uint32_t &crc) {
    service();
    if (!open_ || owner_ != owner) return -221;
    // FatFs does not lock: <name> is not replaced while an SCPI or wireless reader has a file open. The
    // upload stays open: END? may be sent again once the reader is done.
    if (storage::openReaders) return -221;
    const FRESULT tail = sector_.enabled() ? sector_.flush(file_) : FR_OK, closed = f_close(&file_);
    release();
    open_ = false; owner_ = nullptr;
    if (tail != FR_OK) { f_unlink(temporary_); return -200; } // Also a full volume; the existing file stays.
    // The extension is the name's: .TMP says nothing about the kind.
    int code = closed == FR_OK ? check(temporary_, ImageFile::kind(final_)) : -200;
    if (!code && directory(final_)) code = -257;
    if (code) { f_unlink(temporary_); return code; } // The existing file stays.
    // The existing <name> moves aside to <name>.OLD and is removed only once the new file holds the name:
    // a failed rename puts it back, and if even that fails it survives as <name>.OLD.
    FRESULT aside = f_rename(final_, aside_);
    if (aside == FR_EXIST) { f_unlink(aside_); aside = f_rename(final_, aside_); } // A stale .OLD beside <name>.
    if (aside != FR_OK && aside != FR_NO_FILE) { f_unlink(temporary_); return -200; }
    if (f_rename(temporary_, final_) != FR_OK) {
        if (aside == FR_OK) f_rename(aside_, final_);
        f_unlink(temporary_);
        return -200;
    }
    f_unlink(aside_); // The new file holds the name: no older copy is needed, a stale one included.
    bytes = written_; crc = crc_.value();
    return 0;
}
int FirmwareUpload::staged(const char *name) {
    service();
    if (open_) return -221; // Still being written; file_ is its.
    const ImageFile::Kind kind = ImageFile::kind(name);
    char file[PathBytes];
    if (kind == ImageFile::Kind::Unsupported || !path(name, file, sizeof file)) return -257;
    FILINFO info{};
    const FRESULT found = f_stat(file, &info);
    if (found == FR_NO_FILE || found == FR_NO_PATH || (found == FR_OK && (info.fattrib & AM_DIR))) return -256;
    if (found != FR_OK) return -200;
    return check(file, kind);
}
} // namespace openosc
