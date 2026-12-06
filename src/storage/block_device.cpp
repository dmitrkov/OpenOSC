#include "openosc/platform/watchdog.hpp"
#include "openosc/storage/block_device.hpp"
#include "openosc/platform/board.hpp"
#include <cstring>

namespace openosc {
namespace {
uint16_t little16(const uint8_t* p) { return p[0] | (uint16_t(p[1]) << 8); }
uint32_t little32(const uint8_t* p) { return little16(p) | (uint32_t(little16(p + 2)) << 16); }
uint32_t bootSectorSize(const uint8_t* p) {
    if (p[510] != 0x55 || p[511] != 0xaa) return 0;
    unsigned bytes = little16(p + 11), cluster = p[13];
    if (bytes < 512 || bytes > 4096 || (bytes & (bytes - 1))) return 0;
    if (!cluster || (cluster & (cluster - 1)) || !little16(p + 14) || !p[16]) return 0;
    return bytes;
}
}

// A volume without the journal keeps FAT copy 2 dirty in the cache after FatFs wrote copy 1 (fork #20):
// the FAT's blocks, from the boot sector in scratch_ at `offset`, take FatPulseMs.
void BlockDevice::fatRegion(uint64_t offset) {
    const uint32_t bytes = little16(scratch_ + 11), reserved = little16(scratch_ + 14);
    const uint32_t size = little16(scratch_ + 22) ? little16(scratch_ + 22) : little32(scratch_ + 36);
    fatBegin_ = uint32_t(offset + uint64_t(reserved) * bytes);
    fatEnd_ = uint32_t(offset + (uint64_t(reserved) + uint64_t(scratch_[16]) * size) * bytes);
}
bool BlockDevice::initialize() {
    cacheValid_ = dirty_ = failedFlush_ = protectedFormat_ = formatMarkPending_ = false;
    fatBegin_ = fatEnd_ = 0;
    visibleBytes_ = nor_.geometry().capacity;
    norWear = &wear_; // The journal's own erases (a replay) count too.
    blocked_ = !journal_.open(scratch_);
    if (blocked_) return false;
    if (journal_.active()) {
        visibleBytes_ = BlockJournal::StockDiskBytes;
        sectorSize_ = BlockJournal::BlockBytes;
        wear_.open(); // The room past the volume is free on the protected one; not counting is no error.
        return true;
    }
    if (!nor_.read(0, scratch_, 512)) return false;
    if (uint32_t size = bootSectorSize(scratch_)) { sectorSize_ = size; fatRegion(0); return true; }
    // Preserve a valid existing MBR; inspect its partition using candidate LBA units.
    if (scratch_[510] == 0x55 && scratch_[511] == 0xaa) {
        uint32_t first = little32(scratch_ + 454);
        for (uint32_t size = 512; size <= 4096; size <<= 1) {
            uint64_t offset = uint64_t(first) * size;
            if (first && offset + 512 <= nor_.geometry().capacity
                && nor_.read(offset, scratch_, 512) && bootSectorSize(scratch_) == size) {
                sectorSize_ = size;
                fatRegion(offset);
                return true;
            }
        }
    }
    sectorSize_ = 512;
    return true; // No formatting: expose the actual raw medium to the host.
}
bool BlockDevice::prepareFormat() {
    if (owner_ != MediaOwner::Local || !sync()) return false;
    if (!journal_.supported()) return true;
    // The user already confirmed formatting. The old journal stops here; its marker goes right before
    // the first block of the new volume is written (writeBlock): a cut before that keeps the old volume.
    journal_.disarm();
    blocked_ = false; // A journal the start refused ("FORMAT INTERRUPTED"): FORMAT is the way out.
    formatMarkPending_ = true;
    cacheValid_ = false;
    visibleBytes_ = BlockJournal::StockDiskBytes;
    sectorSize_ = BlockJournal::BlockBytes;
    protectedFormat_ = true;
    return true;
}
bool BlockDevice::completeFormat() {
    if (!protectedFormat_) {
        // The new volume's FAT for FatPulseMs: the boot sector read into the cache block, given up first.
        if (!sync()) return false;
        cacheValid_ = false;
        fatBegin_ = fatEnd_ = 0;
        if (nor_.read(0, scratch_, 512) && bootSectorSize(scratch_)) fatRegion(0);
        return true;
    }
    if (owner_ != MediaOwner::Local || !sync() || !journal_.enable()) return false;
    protectedFormat_ = false;
    wear_.open(); // The protected volume's spare room is free now (fork #27): counting starts at once.
    return true;
}
bool BlockDevice::writeBlock(uint32_t physical) {
    if (journal_.active()) {
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            if (journal_.write(physical, scratch_)) return true;
            Watchdog::progress();
        }
        return false;
    }
    if (formatMarkPending_) { // FORMAT's first block (fork #34): the old marker can no longer stand.
        blocked_ = !journal_.markFormat();
        if (blocked_) return false;
        formatMarkPending_ = false;
    }
    // A failure after the erase leaves the block blank: write the whole image again.
    bool written = false;
    for (unsigned attempt = 0; attempt < 3 && !written; ++attempt) {
        written = nor_.writeSector(physical, scratch_);
        if (!written) Watchdog::progress(); // Each attempt may wait out ready()'s 5 s; the policy allows one.
    }
    if (!written) return false;
    Watchdog::progress(); // A NOR sector rewritten: progress of whatever file operation asked for it.
    Board::service();
    return true;
}
bool BlockDevice::flush() {
    if (!cacheValid_ || !dirty_) return true;
    if (!writeBlock(cached_)) {
        failedFlush_ = journal_.active();
        return false;
    }
    dirty_ = failedFlush_ = false;
    return true;
}
bool BlockDevice::setOwner(MediaOwner owner) {
    if (blocked_ && owner == MediaOwner::Host) return false;
    if (owner == owner_) return true;
    if (!flush()) return false; // The dirty block stays, and so does the owner.
    cacheValid_ = false; // The host reads and writes the NOR itself.
    owner_ = owner;
    return true;
}
// A dirty block is not written early for it (its erase, the wear it measures): the last summary then.
bool BlockDevice::wear(NorWear::Summary& summary) {
    if (owner_ == MediaOwner::Local && wear_.counting() && !dirty_) {
        cacheValid_ = false; // scratch_ counts now.
        wearKnown_ = wear_.summary(scratch_, wearSummary_);
    }
    summary = wearSummary_;
    return wearKnown_;
}
void BlockDevice::serviceWear() {
    if (owner_ != MediaOwner::Local || dirty_ || !wear_.due()) return;
    cacheValid_ = false;
    wear_.fold(scratch_);
}
bool BlockDevice::service(uint32_t now, bool idle) {
    if (idle) serviceWear(); // Nothing dirty to flush: the counter's fold, rarely, in the same quiet.
    if (!idle || !dirty_ || owner_ != MediaOwner::Local) return false;
    const bool fat = cached_ + 4096 > fatBegin_ && cached_ < fatEnd_; // The block holds part of a FAT copy.
    const uint32_t pulse = fat ? FatPulseMs : PulseMs;
    if (int32_t(now - dirtyAt_) < int32_t(pulse) || int32_t(now - writtenAt_) < int32_t(QuietMs)) return false;
    if (flush()) return true;
    // A failing NOR: the next pulse in PulseMs, also for a FAT block, not every pass (the next sync reports it).
    dirtyAt_ = now + PulseMs - pulse;
    return false;
}

bool BlockDevice::valid(uint32_t lba, uint32_t count, MediaOwner requester) const {
    return !blocked_ && requester == owner_ && lba <= sectorCount() && count <= sectorCount() - lba;
}
bool BlockDevice::read(uint32_t lba, uint32_t count, uint8_t* data, MediaOwner requester) {
    if (!valid(lba, count, requester) || (!data && count)) return false;
    return !count || readBytes(lba * sectorSize_, count * sectorSize_, data, requester);
}
bool BlockDevice::readBytes(uint32_t address, uint32_t bytes, uint8_t* data, MediaOwner requester) {
    const uint64_t capacity = uint64_t(sectorCount()) * sectorSize_;
    if (blocked_ || requester != owner_ || (!data && bytes) || address > capacity || bytes > capacity - address) return false;
    if (!bytes) return true;
    // A host read must not return data from an erase/program that has yet to finish successfully.
    if (requester == MediaOwner::Host && dirty_) return false;
    if (cacheValid_ && dirty_ && address >= cached_) {
        const uint32_t offset = address - cached_;
        if (offset < sizeof scratch_ && bytes <= sizeof scratch_ - offset) {
            std::memcpy(data, scratch_ + offset, bytes);
            return true;
        }
    }
    if (!nor_.read(address, data, bytes)) return false;
    if (cacheValid_ && dirty_ && address < cached_ + 4096 && cached_ < address + bytes) { // Newer than the NOR.
        const uint32_t from = address > cached_ ? address : cached_, to = address + bytes < cached_ + 4096 ? address + bytes : cached_ + 4096;
        std::memcpy(data + (from - address), scratch_ + (from - cached_), to - from);
    }
    journal_.presentBootState(address, data, bytes);
    return true;
}
bool BlockDevice::write(uint32_t lba, uint32_t count, const uint8_t* data, MediaOwner requester) {
    if (!valid(lba, count, requester) || (!data && count)) return false;
    // A committed record owns this exact cache image until its retry finishes.
    if (failedFlush_ && count && !flush()) return false;
    if (journal_.active() && lba == 0 && count) {
        if (!flush() || !journal_.writeBoot(data)) return false;
        ++lba;
        --count;
        data += sectorSize_;
    }
    uint32_t address = lba * sectorSize_;
    uint32_t remaining = count * sectorSize_;
    while (remaining) {
        const uint32_t physical = address & ~4095U;
        const uint32_t offset = address & 4095U;
        uint32_t chunk = 4096 - offset;
        if (chunk > remaining) chunk = remaining;
        if (!cacheValid_ || cached_ != physical) { // Another block: the cached one goes first (writes stay in order).
            if (!flush()) return false;
            cacheValid_ = false;
            if (chunk < 4096 && !nor_.read(physical, scratch_, sizeof scratch_)) return false;
            cached_ = physical; cacheValid_ = true;
        }
        std::memcpy(scratch_ + offset, data, chunk);
        const uint32_t now = Board::milliseconds();
        if (!dirty_) dirtyAt_ = now;
        dirty_ = true; writtenAt_ = now;
        // Host writes are write-through. On error the entire pending block remains in RAM for retry.
        if (requester == MediaOwner::Host && !flush()) return false;
        address += chunk;
        data += chunk;
        remaining -= chunk;
    }
    return true;
}
bool BlockDevice::sync() { return flush() && nor_.ready(); }
}

