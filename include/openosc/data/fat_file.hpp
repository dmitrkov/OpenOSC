#pragma once
#include "openosc/data/status.hpp"
#include "openosc/storage/filesystem.hpp"
#include "openosc/storage/sector_buffer.hpp"
#include "openosc/update/crc32.hpp"

namespace openosc {
class FatDataFile {
public:
    static constexpr uint32_t FreeHeadroom = 8192;
    // `sectors`: small writes reach FatFs as whole aligned sectors (NOR wear, fork #26), gathered in 4 KiB
    // of the LVGL heap from begin() until the tail is written (no static RAM is left for them); none
    // free, or `sectors` false (a writer of whole sectors), each write goes to FatFs as it comes.
    explicit FatDataFile(Filesystem &fs, bool sectors = false) : fs_(fs), sectors_(sectors) {}
    ~FatDataFile();
    bool begin(const char *directory, const char *prefix, const char *extension, uint64_t reserveBytes);
    bool write(const void *data, size_t bytes); // A short write (the volume full) is NoSpace.
    // A file of unknown final size (the waveform CSV.gz): written only while the bytes, and a cluster
    // they may start, leave FreeHeadroom of the volume free (the physical count), else NoSpace.
    bool writeWithinHeadroom(const void *data, size_t bytes);
    bool sync(); // The size so far reaches the directory: a power cut keeps the .TMP's data.
    bool commit();
    DataStatus commitStep();
    void cancel(bool keep = false); // keep: the .TMP stays (written data survives); else it is deleted.
    void discard(); // Also a .TMP a failure or cancel(true) kept: deleted, nothing of it stays.
    const char *path() const { return final_; }
    DataStatus status() const { return status_; }

private:
    bool fail(DataStatus status);
    bool flushed(FRESULT result); // A SectorBuffer result: FR_DENIED is NoSpace.
    void releaseSector();
    Filesystem &fs_;
    bool sectors_;
    uint8_t *heap_ = nullptr;
    storage::SectorBuffer sector_{nullptr};
    FIL file_{};
    bool open_ = false, verifying_ = false, staged_ = false; // staged_: the .TMP exists (until renamed or deleted).
    uint64_t bytes_ = 0, verifiedBytes_ = 0;
    Crc32 crc_, verified_;
    char final_[96]{}, temporary_[96]{};
    DataStatus status_ = DataStatus::NoData;
};
} // namespace openosc
