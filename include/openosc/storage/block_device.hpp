#pragma once
#include "openosc/storage/block_journal.hpp"
#include "openosc/storage/nor_flash.hpp"
#include "openosc/storage/nor_wear.hpp"

namespace openosc {
enum class MediaOwner : uint8_t { Local, Host };

class BlockDevice {
public:
    explicit BlockDevice(NorFlash& nor) : nor_(nor), journal_(nor), wear_(nor) {}
    bool initialize();
    bool read(uint32_t lba, uint32_t count, uint8_t* data, MediaOwner requester);
    // Any bytes of the medium, as read() gives their sectors (the owner's rule, the newest cached block).
    bool readBytes(uint32_t address, uint32_t bytes, uint8_t* data, MediaOwner requester);
    bool write(uint32_t lba, uint32_t count, const uint8_t* data, MediaOwner requester);
    bool sync(); // The cached block written, then the NOR idle.
    bool flush(); // The cached block written; no NOR access when nothing is cached.
    // The idle pulse: a block dirty for PulseMs is written while `idle` (nobody using the device, the
    // caller's call) and writes have paused for QuietMs. Syncs flush whatever the state. True: written.
    bool service(uint32_t now, bool idle);
    // FatPulseMs: a FAT block on a volume without the journal (FatFs's second copy waits there; fork #20).
    static constexpr uint32_t QuietMs = 500, PulseMs = 30000, FatPulseMs = 2000;
    uint32_t sectorSize() const { return sectorSize_; }
    uint32_t sectorCount() const { return visibleBytes_ / sectorSize_; }
    uint32_t eraseBlockSize() const { return nor_.geometry().eraseSize; }
    MediaOwner owner() const { return owner_; }
    bool setOwner(MediaOwner owner); // Flushes first (false: still Local). The host (its interrupt) writes through.
    const char* error() const { return journal_.error() ? journal_.error() : nor_.error(); }
    bool prepareFormat();
    bool completeFormat();
    unsigned formatFatCopies() const { return protectedFormat_ ? 1U : 2U; }
    bool journaled() const { return journal_.active(); }
    // The chip has room for the journal, but the volume is not the protected format (fork #25): every
    // block write is unprotected until FORMAT in Recovery.
    bool unprotected() const { return journal_.supported() && !journal_.active(); }
    // The NOR's erase counts (fork #27), counted on the protected volume only: its room past the volume.
    // wear(): exact when the disk is ours and its cache clean (the cache block holds the counts), else the
    // last such (Recovery's host, a dirty block); false: none yet. keepWear(): the counts in RAM to the NOR
    // (an unmount). serviceWear(): the log folded while nothing is dirty and the disk is ours.
    bool wear(NorWear::Summary& summary);
    bool keepWear() { return wear_.flush(); }
    void serviceWear();
private:
    bool valid(uint32_t lba, uint32_t count, MediaOwner requester) const;
    bool writeBlock(uint32_t physical);
    void fatRegion(uint64_t offset);
    NorFlash& nor_;
    BlockJournal journal_;
    NorWear wear_;
    NorWear::Summary wearSummary_{};
    bool wearKnown_ = false;
    uint32_t sectorSize_ = 512, visibleBytes_ = 0;
    volatile MediaOwner owner_ = MediaOwner::Local;
    // Local writes: one 4 KiB erase block kept in RAM, so its sectors cost one erase, not one each.
    alignas(4) uint8_t scratch_[4096];
    uint32_t cached_ = 0, dirtyAt_ = 0, writtenAt_ = 0;
    uint32_t fatBegin_ = 0, fatEnd_ = 0; // Bytes of the FAT copies without the journal (0, 0: none).
    bool cacheValid_ = false, dirty_ = false, failedFlush_ = false, protectedFormat_ = false, blocked_ = false;
    bool formatMarkPending_ = false; // FORMAT has not written a block yet: the old journal's marker stands.
};
void registerFatDevice(BlockDevice* device);
}

