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
class Sectors final : public LocalSectors {
public:
    explicit Sectors(BlockDevice& disk) : LocalSectors(disk), start_(Board::milliseconds()) {}
    bool read(uint32_t sector, uint8_t* data) override { return !expired() && LocalSectors::read(sector, data); }
    bool expired() const { return Board::milliseconds() - start_ >= LimitMs; }
private:
    uint32_t start_;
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
    const bool checked = checker->healRoot(heal) && !sectors.expired();
    checker->~Checker();
    if (!checked) return Result::Unchecked;
    switch (heal) {
    case fat::RootHeal::Restored: return Result::Restored;
    case fat::RootHeal::Moved: return Result::Moved;
    case fat::RootHeal::Damaged: return Result::Damaged;
    case fat::RootHeal::None: break;
    }
    return Result::Clean;
}
} // namespace openosc
