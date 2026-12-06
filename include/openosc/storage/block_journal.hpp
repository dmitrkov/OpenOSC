#pragma once
#include <cstdint>

namespace openosc {
class NorFlash;

class BlockJournal {
public:
    static constexpr uint32_t BlockBytes = 4096;
    static constexpr uint32_t StockDiskBytes = 14 * 1024 * 1024;
    // The stock 16 MiB bootloader exports the first 14 MiB. Keep journal blocks out of that view; the NOR
    // wear counter (NorWear) lives between that view and the marker.
    static constexpr uint32_t ChipBytes = 16 * 1024 * 1024;
    static constexpr uint32_t SlotCount = 32;
    static constexpr uint32_t SlotBytes = 2 * BlockBytes;
    static constexpr uint32_t MarkerAddress = ChipBytes - (SlotCount * SlotBytes + BlockBytes);
    explicit BlockJournal(NorFlash& nor) : nor_(nor) {}
    bool supported() const;
    bool open(uint8_t* scratch);
    // FORMAT (fork #34): disarm() at its start stops the journal in RAM only; markFormat(), right before
    // the first block of the new volume reaches the NOR, replaces the old volume's marker with the
    // format's (a start then reports "FORMAT INTERRUPTED"). A cut before it keeps the old volume.
    void disarm();
    bool markFormat();
    bool enable();
    bool write(uint32_t target, const uint8_t* data);
    bool writeBoot(const uint8_t* data);
    void presentBootState(uint32_t address, uint8_t* data, uint32_t size) const;
    bool active() const { return active_; }
    const char* error() const { return error_; }

private:
    struct Volume {
        uint32_t fingerprint = 0, root = 0, rootBytes = 0; // fingerprint: the boot sector's but its label.
        uint8_t bootState = 0;
        uint32_t legacy = 0; // With the label, as builds before fork #25 marked the volume.
    };
    struct Record {
        uint32_t magic, sequence, target, dataCrc, bootState, crc;
    };
    static_assert(MarkerAddress >= StockDiskBytes);
    static constexpr uint32_t CompleteOffset = 256;
    static constexpr uint32_t slotAddress(uint32_t slot) { return MarkerAddress + BlockBytes + slot * SlotBytes; }
    bool scan();
    bool finish(const uint8_t* data);
    bool publish(uint32_t slot, Record& record);
    bool saveBootState(uint32_t state);
    bool readVolume(Volume& volume);
    bool reconcileStockRoot(const Volume& volume, uint8_t* scratch);
    bool removeStockLongName(uint32_t address, uint32_t entry, uint8_t* scratch);
    bool clearMetadata(uint32_t address);
    bool clearSlots();
    bool markVolume(uint32_t fingerprint);
    bool takeOver(const Volume& volume);
    bool recordIntent(const Volume& volume);
    bool findIntent(uint32_t fingerprint, uint32_t& matching);
    bool finishTakeover(const Volume& volume);
    bool fail(const char* error);
    NorFlash& nor_;
    const char* error_ = nullptr;
    Record record_{};
    uint32_t slot_ = SlotCount - 1;
    bool active_ = false, pending_ = false, rescan_ = false;
};
} // namespace openosc
