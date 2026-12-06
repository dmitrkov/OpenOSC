#pragma once
#include <cstdint>

namespace openosc {
class NorFlash;

// The SPI NOR's erases per 4 KiB block (fork #27): the chip reports no wear, so the driver counts its
// own erases (NorFlash::eraseSector), from the day OpenOSC counts them on; not the factory boot's, nor
// those before. In 18 + 16 blocks of the protected volume's spare room past it (Base, before the block
// journal), with ~0.3 KiB of RAM:
// - two copies of the totals (a header block, then 4096 counts, stored inverted so an erased copy holds
//   zeros), the newer valid one in force;
// - a log of the erases since: 2-byte entries, gathered in RAM and written a whole page at a time (each
//   page programmed once); its blocks name the copy they extend;
// - fold(): a new copy from the one in force and the log, its header written last, so a cut anywhere
//   leaves the previous copy with its log: nothing lost, nothing counted twice.
// The entries still in RAM at a cut are lost: the counts are lower bounds. With the log full and no fold
// yet, entries are dropped and counted as lost. Only on the protected volume (BlockDevice): elsewhere
// the room belongs to the volume. Main loop only; the counter's own erases are not counted.
class NorWear {
public:
    static constexpr uint32_t BlockBytes = 4096, Blocks = 4096;       // The 16 MiB chip's erase blocks.
    static constexpr uint32_t Base = 14 * 1024 * 1024;                // BlockJournal::StockDiskBytes.
    static constexpr uint32_t CopyBlocks = 5, LogBlocks = 16, PageBytes = 256, Pages = BlockBytes / PageBytes;
    static constexpr uint32_t Entries = PageBytes / 2, LogEntries = LogBlocks * (Pages - 1) * Entries;
    static constexpr uint32_t RatedErases = 100000; // The minimum SPI NOR data sheets give a sector.
    static constexpr uint32_t SlowMs = 200;         // An erase this long is logged (a sign of wear).
    struct Summary {
        uint32_t total = 0, maxErases = 0, block = 0; // Erases counted, and the most of one block (its index).
        uint32_t errors = 0, slowestMs = 0, lost = 0; // Failed erases and programs; the longest erase; dropped.
        uint32_t percent() const { return uint32_t(uint64_t(maxErases) * 100 / RatedErases); } // Of the rating.
        // Back up and plan a new chip: a block at 80 % of the rating, or any failed erase or program.
        bool warning() const { return errors || maxErases >= RatedErases / 5 * 4; }
    };
    explicit NorWear(NorFlash &nor) : nor_(nor) {}
    // The counts in force, or new ones on an empty room. False: not counting (the chip is not 16 MiB
    // with 4 KiB blocks, or the room cannot be read or prepared).
    bool open();
    bool counting() const { return open_; }
    // NorFlash's hooks: an erase of `address` that took `ms` (`ok`: it verified); a program that did not.
    void erased(uint32_t address, uint32_t ms, bool ok);
    void failed();
    bool flush();                           // The entries in RAM to the log (a page, programmed once).
    bool due() const;                       // The log three quarters full: fold() when idle.
    bool fold(uint8_t *scratch);            // scratch: BlockBytes, free for the call.
    bool summary(uint8_t *scratch, Summary &out); // Exact: the copy, the log and RAM.

private:
    void add(uint16_t entry);
    bool prepareLog();
    bool tally(uint32_t first, uint32_t *counts, bool withBuffer, bool others, Summary &s);
    bool count(uint8_t *scratch, unsigned target, bool withBuffer, Summary &s, uint32_t &dataCrc);
    uint32_t copyAddress(unsigned copy) const { return Base + copy * CopyBlocks * BlockBytes; }
    uint32_t logAddress(unsigned block) const { return Base + (2 * CopyBlocks + block) * BlockBytes; }
    NorFlash &nor_;
    uint16_t buffer_[Entries]{};
    uint32_t used_ = 0, lost_ = 0, sequence_ = 0, logBlock_ = 0, page_ = 0;
    uint32_t errors_ = 0, slowestMs_ = 0, savedLost_ = 0; // The copy in force's header.
    unsigned copy_ = 0;
    bool open_ = false, busy_ = false;
};
static_assert(NorWear::Base + (2 * NorWear::CopyBlocks + NorWear::LogBlocks) * NorWear::BlockBytes
                  <= 16 * 1024 * 1024 - (32 * 2 * 4096 + 4096),
              "The counter's room ends before the block journal's marker (block_journal.hpp)");
extern NorWear *norWear; // The driver's counter (nullptr: none).
} // namespace openosc
