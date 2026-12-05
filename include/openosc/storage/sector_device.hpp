#pragma once
#include <cstdint>

namespace openosc {
class SectorDevice {
public:
    virtual uint32_t sectorSize() const = 0;
    virtual uint32_t sectorCount() const = 0;
    virtual uint32_t eraseBlockSize() const { return sectorSize(); }
    virtual bool read(uint32_t sector, uint8_t* data) = 0;
    virtual bool write(uint32_t sector, const uint8_t* data) = 0;
    virtual bool sync() = 0;
    // The journal keeps the boot sector as the stock loader mounts it: only its state flags change.
    virtual bool bootLocked() const { return false; }
    virtual const char* error() const { return nullptr; } // Why the last write was refused, if known.
protected:
    ~SectorDevice() = default;
};
}
