#pragma once
// A RAM image of the protected NOR volume for the storage tests: one SectorDevice for the raw FAT checker
// and the FatFs disk functions over the same bytes. Include it in exactly one file of a test: it defines
// FatFs's disk_* functions.
#include "ff.h"
#include "diskio.h"
#include "openosc/storage/sector_device.hpp"
#include <cstring>
#include <vector>

namespace test {
class RamDisk : public openosc::SectorDevice {
public:
    // The journaled volume: 14 MiB of 4 KiB sectors (BlockJournal::StockDiskBytes, block_device.cpp).
    static constexpr uint32_t SectorBytes = 4096, Sectors = 14 * 1024 * 1024 / SectorBytes;
    RamDisk() : bytes(size_t(Sectors) * SectorBytes, 0xff), writes(Sectors, 0) {}
    uint32_t sectorSize() const override { return SectorBytes; }
    uint32_t sectorCount() const override { return Sectors; }
    bool read(uint32_t sector, uint8_t* data) override {
        if (sector >= Sectors) return false;
        std::memcpy(data, &bytes[size_t(sector) * SectorBytes], SectorBytes);
        return true;
    }
    // As the journal takes a boot sector (BlockJournal::writeBoot): only the FAT12/16 state bits of byte 37
    // may change; anything else is refused.
    bool write(uint32_t sector, const uint8_t* data) override {
        if (sector >= Sectors || failing) return false; // failing: a refusal that leaves no reason.
        if (writesLeft == 0) return false;               // The power cut: nothing from here on is written.
        if (writesLeft > 0) --writesLeft;
        uint8_t* target = &bytes[size_t(sector) * SectorBytes];
        refusal = nullptr;
        if (locked && sector == 0) {
            for (uint32_t i = 0; i < SectorBytes; ++i)
                if (target[i] != data[i] && (i != 37 || ((target[i] ^ data[i]) & ~3U))) {
                    refusal = "FORMAT PROTECTED FAT IN RECOVERY"; // BlockJournal::writeBoot's refusal.
                    return false;
                }
        }
        std::memcpy(target, data, SectorBytes);
        ++writes[sector];
        return true;
    }
    bool sync() override { return true; }
    bool bootLocked() const override { return locked; }
    const char* error() const override { return refusal; }
    uint8_t* sector(uint32_t index) { return &bytes[size_t(index) * SectorBytes]; }
    std::vector<uint8_t> bytes;
    // Writes each sector took: on the device each is a journaled block write, an erase of its home block
    // (NOR wear, fork #26).
    std::vector<uint32_t> writes;
    uint32_t written() const {
        uint32_t sum = 0;
        for (const uint32_t n : writes) sum += n;
        return sum;
    }
    bool locked = false, failing = false;
    int writesLeft = -1; // Sector writes before a power cut; -1: no cut.
    const char* refusal = nullptr;
};

inline RamDisk* mounted = nullptr;
inline FATFS fatfs;

// The protected format of Formatter::service (formatter.cpp): one FAT, metadata aligned to the 4 KiB
// erase block, 512 root entries, 4 KiB clusters first; then the label the factory boot sets.
inline bool format(RamDisk& disk) {
    mounted = &disk;
    alignas(4) static uint8_t workspace[4096];
    const MKFS_PARM parameters = {FM_FAT | FM_FAT32 | FM_SFD | FM_ALIGN_METADATA, 1, 1, 512, 4096};
    return f_mkfs("", &parameters, workspace, sizeof workspace) == FR_OK && f_mount(&fatfs, "", 1) == FR_OK
        && f_setlabel("FLASH") == FR_OK && f_unmount("") == FR_OK;
}
inline bool mount(RamDisk& disk) { mounted = &disk; return f_mount(&fatfs, "", 1) == FR_OK; }
inline bool unmount() { return f_unmount("") == FR_OK; }
inline bool writeFile(const char* path, const void* data, UINT size) {
    FIL file;
    UINT written = 0;
    const bool ok = f_open(&file, path, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK
        && f_write(&file, data, size, &written) == FR_OK && written == size;
    return f_close(&file) == FR_OK && ok;
}
inline bool readFile(const char* path, std::vector<uint8_t>& data) {
    FIL file;
    if (f_open(&file, path, FA_READ) != FR_OK) return false;
    data.resize(f_size(&file));
    UINT read = 0;
    const bool ok = f_read(&file, data.data(), UINT(data.size()), &read) == FR_OK && read == data.size();
    return f_close(&file) == FR_OK && ok;
}
} // namespace test

extern "C" {
DSTATUS disk_initialize(BYTE) { return test::mounted ? 0 : STA_NOINIT; }
DSTATUS disk_status(BYTE) { return test::mounted ? 0 : STA_NOINIT; }
DRESULT disk_read(BYTE, BYTE* buffer, LBA_t sector, UINT count) {
    for (UINT i = 0; i < count; ++i)
        if (!test::mounted->read(sector + i, buffer + i * test::RamDisk::SectorBytes)) return RES_ERROR;
    return RES_OK;
}
DRESULT disk_write(BYTE, const BYTE* buffer, LBA_t sector, UINT count) {
    for (UINT i = 0; i < count; ++i)
        if (!test::mounted->write(sector + i, buffer + i * test::RamDisk::SectorBytes)) return RES_ERROR;
    return RES_OK;
}
DRESULT disk_ioctl(BYTE, BYTE command, void* buffer) {
    switch (command) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *static_cast<LBA_t*>(buffer) = test::RamDisk::Sectors; return RES_OK;
    case GET_SECTOR_SIZE: *static_cast<WORD*>(buffer) = test::RamDisk::SectorBytes; return RES_OK;
    case GET_BLOCK_SIZE: *static_cast<DWORD*>(buffer) = 1; return RES_OK;
    default: return RES_PARERR;
    }
}
}
