#include "openosc/storage/json_files.hpp"
#include "ff.h"
#include <cstdio>
#include <cstring>

namespace openosc {
JsonFiles::ReadResult JsonFiles::read(const char* path, char* output, size_t capacity, size_t& bytes) {
    bytes = 0;
    FIL file{};
    const FRESULT opened = f_open(&file, path, FA_READ);
    if (opened == FR_NO_FILE || opened == FR_NO_PATH) return ReadResult::Missing;
    if (opened != FR_OK) return ReadResult::StorageError;
    const size_t size = f_size(&file);
    const bool badSize = !size || size >= capacity;
    UINT count = 0;
    const FRESULT read = badSize ? FR_OK : f_read(&file, output, size, &count);
    const FRESULT closed = f_close(&file);
    if (read != FR_OK || closed != FR_OK || (!badSize && count != size)) return ReadResult::StorageError;
    if (badSize) return ReadResult::BadSize;
    bytes = count; output[count] = 0;
    return ReadResult::Complete;
}
bool JsonFiles::archiveBad(const char* path) {
    const char* dot = std::strrchr(path, '.');
    if (!dot || dot - path > 80) return false;
    char archived[PathBytes];
    for (unsigned n = 1; n <= 9999; ++n) {
        std::snprintf(archived, sizeof archived, "%.*s.bad.%04u%s", int(dot - path), path, n, dot);
        FILINFO info{};
        const FRESULT exists = f_stat(archived, &info);
        if (exists == FR_OK) continue;
        if (exists != FR_NO_FILE) return false;
        return f_rename(path, archived) == FR_OK;
    }
    return false;
}
bool JsonFiles::previousPath(const char* path, char* output, size_t size) {
    const char* dot = path ? std::strrchr(path, '.') : nullptr;
    if (!dot || !output) return false;
    const int length = std::snprintf(output, size, "%.*s.previous%s", int(dot - path), path, dot);
    return length > 0 && size_t(length) < size;
}
bool JsonFiles::temporaryPath(const char* path, char* output, size_t size) {
    if (!path || !output) return false;
    const int length = std::snprintf(output, size, "%s.tmp", path);
    return length > 0 && size_t(length) < size;
}
bool JsonFiles::finish(const char* path) {
    char temporary[PathBytes];
    return temporaryPath(path, temporary, sizeof temporary) && f_rename(temporary, path) == FR_OK;
}
namespace {
bool matches(const char* path, const char* text, size_t bytes) {
    FIL file{};
    if (f_open(&file, path, FA_READ) != FR_OK) return false;
    bool equal = f_size(&file) == bytes;
    uint8_t buffer[256];
    for (size_t offset = 0; equal && offset < bytes;) {
        const size_t chunk = bytes - offset > sizeof buffer ? sizeof buffer : bytes - offset;
        UINT count = 0;
        equal = f_read(&file, buffer, chunk, &count) == FR_OK && count == chunk
            && std::memcmp(buffer, text + offset, chunk) == 0;
        offset += chunk;
    }
    return f_close(&file) == FR_OK && equal;
}
// `text` from the start of an open file, cut to its size, synced and closed, then compared.
bool rewrite(FIL& file, const char* path, const char* text, size_t bytes) {
    UINT written = 0;
    const FRESULT write = f_write(&file, text, bytes, &written);
    const FRESULT cut = write == FR_OK ? f_truncate(&file) : write;
    const FRESULT synced = f_sync(&file), closed = f_close(&file);
    return write == FR_OK && written == bytes && cut == FR_OK && synced == FR_OK && closed == FR_OK
        && matches(path, text, bytes);
}
} // namespace
bool JsonFiles::overwrite(const char* path, const char* text, size_t bytes) {
    if (!path || !text || !bytes) return false;
    FIL file{};
    if (f_open(&file, path, FA_WRITE | FA_OPEN_EXISTING) != FR_OK) return false;
    if (f_size(&file) != bytes) {
        f_close(&file);
        return false;
    }
    return rewrite(file, path, text, bytes);
}
bool JsonFiles::write(const char* path, const char* text, size_t bytes) {
    if (!path || !text || std::strlen(path) > 90 || !bytes) return false;
    FILINFO info{};
    const FRESULT exists = f_stat(path, &info);
    if (exists != FR_OK && exists != FR_NO_FILE) return false;
    if (exists == FR_OK && matches(path, text, bytes)) return true; // No rename or erase for identical data.
    char temporary[PathBytes], previous[PathBytes];
    if (!temporaryPath(path, temporary, sizeof temporary) || !previousPath(path, previous, sizeof previous)) return false;
    // NOR wear (fork #26): the previous copy, about to be replaced anyway, becomes the .tmp and its
    // clusters take the new text: no FAT write when it needs as many clusters (a new .tmp took a cluster
    // and the unlink freed one; fewer: the truncate frees the rest), and one directory write fewer. Only
    // where its clusters hold the text, so nothing is allocated and a full volume cannot cut it short;
    // `path` stays valid throughout, as with a new .tmp.
    const auto restage = [&]() {
        FILINFO old{};
        FATFS* fs = nullptr;
        DWORD free = 0;
        if (exists != FR_OK || f_stat(previous, &old) != FR_OK || f_getfree("", &free, &fs) != FR_OK || !fs) return false;
        const uint64_t cluster = uint64_t(fs->csize) * fs->ssize;
        if (!old.fsize || (bytes + cluster - 1) / cluster > (old.fsize + cluster - 1) / cluster) return false;
        const FRESULT stale = f_unlink(temporary); // A .tmp left beside a valid `path`: not the newest copy.
        if ((stale != FR_OK && stale != FR_NO_FILE) || f_rename(previous, temporary) != FR_OK) return false;
        FIL file{};
        if (f_open(&file, temporary, FA_WRITE | FA_OPEN_EXISTING) == FR_OK && rewrite(file, temporary, text, bytes))
            return true;
        f_unlink(temporary); // No partial copy left beside `path`; the old previous copy is lost with it.
        return false;
    };
    // The verified temporary copy; `full`: the volume had no room for it. A failure deletes it.
    const auto stage = [&](bool& full) {
        full = false;
        FIL file{};
        const FRESULT opened = f_open(&file, temporary, FA_WRITE | FA_CREATE_ALWAYS);
        if (opened != FR_OK) { full = opened == FR_DENIED; return false; }
        UINT written = 0;
        const FRESULT write = f_write(&file, text, bytes, &written);
        const FRESULT synced = f_sync(&file), closed = f_close(&file);
        full = write == FR_OK && written != bytes; // FatFs stops short at the last free cluster.
        if (write == FR_OK && !full && synced == FR_OK && closed == FR_OK && matches(temporary, text, bytes)) return true;
        f_unlink(temporary); // No partial or empty copy left beside `path`.
        return false;
    };
    bool full = false;
    if (!restage() && !stage(full)) {
        // A full volume (fork #19): the previous copy makes room, as the rename below would replace it
        // anyway; `path` itself stays until the new copy is verified.
        if (!full || exists != FR_OK) return false;
        // Only if that is room enough: else the copy stays for a later restore.
        FATFS* fs = nullptr;
        DWORD free = 0;
        FILINFO old{};
        if (f_getfree("", &free, &fs) != FR_OK || !fs || f_stat(previous, &old) != FR_OK) return false;
        const uint64_t cluster = uint64_t(fs->csize) * fs->ssize;
        if ((uint64_t(free) + (old.fsize + cluster - 1) / cluster) * cluster < bytes) return false;
        const FRESULT removed = f_unlink(previous);
        if ((removed != FR_OK && removed != FR_NO_FILE) || !stage(full)) return false;
    }
    bool moved = false;
    if (exists == FR_OK) {
        // `path` still in place on these failures: the .tmp goes, as after a rollback below.
        const FRESULT removed = f_unlink(previous);
        if (removed != FR_OK && removed != FR_NO_FILE) { f_unlink(temporary); return false; }
        if (f_rename(path, previous) != FR_OK) { f_unlink(temporary); return false; }
        moved = true;
    }
    if (f_rename(temporary, path) == FR_OK) return true;
    // Rolled back: the .tmp goes, or a later load would take it as the newest copy once `path` is gone
    // (fork #18). Kept when `path` could not be put back: then it is the newest copy there is.
    if (moved && f_rename(previous, path) == FR_OK) f_unlink(temporary);
    return false;
}
}
