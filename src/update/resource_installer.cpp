#include "openosc/update/resource_installer.hpp"
#include "openosc/update/crc32.hpp"
#include "openosc/storage/fat_write.hpp"
#include "openosc/storage/open_file.hpp"
#include "openosc/storage/file_extents.hpp"
#include <cstring>
#include <strings.h>

namespace openosc {
namespace {
bool absent(FRESULT result) { return result == FR_NO_FILE || result == FR_NO_PATH; }
} // namespace

// Its size and CRC, read back from the volume. Unreadable is no verdict on the file: Error.
ResourceInstaller::Check ResourceInstaller::check(const char* path, const PackageResource& resource) {
    OpenFile file;
    if (!file.open(path, FA_READ)) return Check::Error;
    if (f_size(&file.file()) != resource.bytes) return file.close() ? Check::Mismatch : Check::Error;
    Crc32 crc;
    for (uint32_t done = 0; done < resource.bytes;) {
        UINT count = 0;
        const uint32_t chunk = resource.bytes - done < bufferBytes_ ? resource.bytes - done : bufferBytes_;
        if (f_read(&file.file(), buffer_, chunk, &count) != FR_OK || count != chunk) return Check::Error;
        crc.update(buffer_, count);
        done += count;
        screen_.progress("CHECKING FONTS", done, resource.bytes);
    }
    if (!file.close()) return Check::Error;
    return crc.value() == resource.crc ? Check::Match : Check::Mismatch;
}
bool ResourceInstaller::room(uint32_t bytes) {
    FATFS* fs = nullptr;
    DWORD clusters = 0;
    if (f_getfree("", &clusters, &fs) != FR_OK || !fs) return false;
    const uint64_t cluster = uint64_t(fs->csize) * fs->ssize;
    return uint64_t(clusters) * cluster >= (uint64_t(bytes) + cluster - 1) / cluster * cluster;
}
// The package's bytes into the temporary file, their CRC taken as they are read.
bool ResourceInstaller::copy(FIL& package, const PackageResource& resource) {
    OpenFile target;
    if (!target.open(FontPackFile::Temporary, FA_CREATE_NEW | FA_WRITE)) return fail("CANNOT CREATE FONT FILE");
    // One run of clusters where the volume has one; else as FatFs allocates (mapped() checks it).
    const FRESULT expanded = f_expand(&target.file(), resource.bytes, 1);
    if (expanded != FR_OK && expanded != FR_DENIED) return fail("FONT FILE WRITE FAILED");
    if (f_lseek(&package, resource.offset) != FR_OK) return fail("CANNOT SEEK FONT RESOURCE");
    Crc32 crc;
    for (uint32_t done = 0; done < resource.bytes;) {
        UINT count = 0, written = 0;
        const uint32_t chunk = resource.bytes - done < bufferBytes_ ? resource.bytes - done : bufferBytes_;
        if (f_read(&package, buffer_, chunk, &count) != FR_OK || count != chunk) return fail("FONT RESOURCE READ FAILED");
        crc.update(buffer_, count);
        if (storage::writeLinked(target.file(), buffer_, count, written) != FR_OK || written != count)
            return fail("FONT FILE WRITE FAILED");
        done += count;
        screen_.progress("COPYING FONTS", done, resource.bytes);
    }
    if (crc.value() != resource.crc) return fail("IMAGE CHANGED. SELECT IT AGAIN.");
    if (f_sync(&target.file()) != FR_OK || !target.close()) return fail("FONT FILE SYNC FAILED");
    return true;
}
// The application reads the pack through FileExtents: a file it could not map is not published.
ResourceInstaller::Check ResourceInstaller::mapped(const char* path) {
    OpenFile file;
    FileExtents extents;
    if (!file.open(path, FA_READ)) return Check::Error;
    const FileExtents::Result result = extents.map(file.file());
    if (!file.close() || result == FileExtents::Result::Unreadable) return Check::Error;
    return result == FileExtents::Result::Mapped ? Check::Match : Check::Mismatch;
}
// The pack's published name, from its CRC and the format its header names (checked by inspect()).
bool ResourceInstaller::name(FIL& package, const PackageResource& resource) {
    uint8_t prefix[FontPackFile::PrefixBytes];
    UINT count = 0;
    published_[0] = 0;
    if (resource.kind != uint32_t(ResourceKind::Fonts) || f_lseek(&package, resource.offset) != FR_OK
        || f_read(&package, prefix, sizeof prefix, &count) != FR_OK || count != sizeof prefix) return false;
    const uint32_t format = prefix[8] | uint32_t(prefix[9]) << 8 | uint32_t(prefix[10]) << 16 | uint32_t(prefix[11]) << 24;
    return FontPackFile::path(resource.crc, format, published_, sizeof published_);
}
bool ResourceInstaller::publish(FIL& package, const PackageResource& resource) {
    if (!name(package, resource)) return fail("UNSUPPORTED PACKAGE RESOURCE");
    const char* path = published_;
    const FRESULT made = f_mkdir(FontPackFile::Directory);
    if (made != FR_OK && made != FR_EXIST) return fail("CANNOT CREATE FONT DIRECTORY");
    FILINFO info{};
    const FRESULT found = f_stat(path, &info);
    if (found != FR_OK && !absent(found)) return fail("CANNOT READ FONT DIRECTORY");
    // A file of that name that checked out wrong (or too scattered to map): replaced once the copy is verified.
    bool replaced = false;
    if (found == FR_OK) {
        if (info.fattrib & AM_DIR) return fail("FONT PATH IS A DIRECTORY");
        Check existing = check(path, resource);
        if (existing == Check::Match) existing = mapped(path);
        if (existing == Check::Match) { error_ = nullptr; return true; }
        // Unread, it may be the installed application's pack: nothing is changed.
        if (existing == Check::Error) return fail("CANNOT READ FONT FILE");
        replaced = true;
    }
    const FRESULT stale = f_unlink(FontPackFile::Temporary); // An earlier attempt's.
    if (stale != FR_OK && !absent(stale)) return fail("CANNOT REMOVE OLD FONT FILE");
    if (!room(resource.bytes)) {
        // The wrong file is of no use to any application: its space may go first.
        if (!replaced || f_unlink(path) != FR_OK || !room(resource.bytes)) return fail("NOT ENOUGH DISK SPACE FOR FONTS");
        replaced = false;
    }
    const bool staged = copy(package, resource)
        && (check(FontPackFile::Temporary, resource) == Check::Match || fail("FONT FILE CHECK FAILED"))
        && (mapped(FontPackFile::Temporary) == Check::Match || fail("DISK TOO FRAGMENTED FOR FONTS"))
        && (!replaced || f_unlink(path) == FR_OK || fail("CANNOT REPLACE FONT FILE"))
        && (f_rename(FontPackFile::Temporary, path) == FR_OK || fail("CANNOT PUBLISH FONT FILE"));
    if (!staged) { f_unlink(FontPackFile::Temporary); return false; }
    error_ = nullptr;
    return true;
}
void ResourceInstaller::prune() {
    char path[FontPackFile::PathBytes];
    const char* keptPath = published_;
    if (!keptPath[0]) return;
    f_unlink(FontPackFile::Temporary);
    const size_t directory = std::strlen(FontPackFile::Directory);
    for (bool removed = true; removed;) { // Again from the start: FatFs does not list a changing directory.
        removed = false;
        DIR folder{};
        if (f_opendir(&folder, FontPackFile::Directory) != FR_OK) return;
        FILINFO info{};
        while (!removed && f_readdir(&folder, &info) == FR_OK && info.fname[0]) {
            if ((info.fattrib & AM_DIR) || !FontPackFile::published(info.fname)) continue;
            std::memcpy(path, FontPackFile::Directory, directory);
            path[directory] = '/';
            std::memcpy(path + directory + 1, info.fname, 17);
            if (strcasecmp(path, keptPath)) removed = true;
        }
        f_closedir(&folder);
        if (removed && f_unlink(path) != FR_OK) return;
    }
}
}
