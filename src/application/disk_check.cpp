#include "openosc/application/disk_check.hpp"
#include "openosc/acquisition/arena.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/watchdog.hpp"
#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/local_sectors.hpp"
#include <new>

namespace openosc {
namespace {
constexpr uint32_t LimitMs = 2500; // As Recovery's startup scan (FatCheckOperation).
// The time limit holds for the check's reads only: once the heal writes, stopping halfway would leave
// it to the next start while this one mounts.
class Sectors final : public LocalSectors {
public:
    explicit Sectors(BlockDevice& disk) : LocalSectors(disk), start_(Board::milliseconds()) {}
    bool read(uint32_t sector, uint8_t* data) override {
        return (writing_ || Board::milliseconds() - start_ < LimitMs) && LocalSectors::read(sector, data);
    }
    bool write(uint32_t sector, const uint8_t* data) override { writing_ = true; return LocalSectors::write(sector, data); }
private:
    uint32_t start_;
    bool writing_ = false;
};
class Progress final : public fat::Observer {
public:
    void checkpoint() override { Watchdog::progress(); }
    void progress(const char*, uint32_t, uint32_t) override { checkpoint(); }
};
} // namespace

DiskCheck::Result DiskCheck::run(BlockDevice& disk) {
    // The checker (its cluster bitmap) needs more than the boot stack has: bank 1 of the capture arena,
    // AXI SRAM that nothing uses before the instruments start and that the MPU keeps uncached
    // (DmaMemory), so no line of it is left to write back over a later capture.
    static_assert(sizeof(fat::Checker) <= scope::AcquisitionArena::BankBytes, "The checker fits one arena bank");
    static_assert(alignof(fat::Checker) <= 32, "Arena banks are 32-byte aligned");
    Sectors sectors(disk);
    Progress progress;
    auto* checker = new (scope::AcquisitionArena::bank(1)) fat::Checker(sectors, progress);
    fat::RootHeal heal = fat::RootHeal::None;
    const bool healed = checker->healRoot(heal);
    // A FAT in question (fork #19): an invalid chain can make a live cluster look free, and the next
    // write would take it. A cut write's long chain is no longer that, nor a torn second FAT copy
    // (FatFs reads the active one); those wait for FAT CHECK without stopping the mount.
    const bool unsafe = healed && !checker->report().writable();
    // FAT copies that differ: a mark in both would spoil RESTORE FAT COPY's intact one (Checker); the
    // start after that repair marks.
    const bool mirrors = checker->report().mirrorErrors;
    checker->~Checker();
    if (unsafe) return Result::Damaged;
    // A heal that failed once it meant to write: /openosc may be lost right now, so no mount may
    // create an empty one. A check that failed (time limit, read error): the mount goes on as before.
    if (!healed) return heal != fat::RootHeal::None ? Result::Damaged : Result::Unchecked;
    if (heal != fat::RootHeal::Damaged && !mirrors) {
        // FAT12 entries split across two sectors, taken out of use while free (fork #20). The volume's
        // buffers in the same bank: the checker is gone.
        static_assert(sizeof(fat::Volume) <= scope::AcquisitionArena::BankBytes, "The volume fits one arena bank");
        Sectors own(disk); // Its own time limit: the check may have used most of the first.
        auto* volume = new (scope::AcquisitionArena::bank(1)) fat::Volume(own);
        unsigned marked = 0;
        if (volume->open()) volume->reserveSplitEntries(marked);
        volume->~Volume();
    }
    switch (heal) {
    case fat::RootHeal::Restored: return Result::Restored;
    case fat::RootHeal::Moved: return Result::Moved;
    case fat::RootHeal::Damaged: return Result::Damaged;
    case fat::RootHeal::None: break;
    }
    return Result::Clean;
}
} // namespace openosc
