#pragma once
// The 16 MiB SPI NOR in RAM for the journal tests: NorFlash's methods as nor_io.cpp has them (erase to
// 0xff, a program clears bits only and is verified, writeSector skips identical data unless forced),
// without the SPI bus. operationsLeft cuts the power: that many erases and programs, then every one
// fails, as when the device loses power mid-write; `torn`: the one the cut stops is half done (the first
// half of a page's bytes, of a sector's), as a real chip may leave it. Include it in exactly one file of
// a test.
#include "openosc/platform/watchdog.hpp"
#include "openosc/storage/nor_flash.hpp"
#include "openosc/storage/nor_wear.hpp"
#include <cstring>
#include <vector>

namespace test {
struct RamNor {
    static constexpr uint32_t Capacity = 16 * 1024 * 1024;
    std::vector<uint8_t> bytes = std::vector<uint8_t>(Capacity, 0xff);
    int operationsLeft = -1; // -1: no cut.
    bool torn = false, cut = false; // cut: the power went (the operation that met it is the torn one).
    bool silent = false; // The chip does not answer: its start and every operation fail (the bus, not the data).
    unsigned erases = 0, operations = 0;
    uint32_t eraseMs = 0; // How long the driver measures an erase to take (its hook's `ms`).
    // True: the operation runs whole. False: the power is cut; `half` then says whether it runs half.
    bool operation(bool& half) {
        half = false;
        if (cut || operationsLeft == 0) {
            half = torn && !cut;
            cut = true;
            return false;
        }
        if (operationsLeft > 0) --operationsLeft;
        ++operations;
        return true;
    }
    void restore() { operationsLeft = -1; cut = false; } // The power back.
};
inline RamNor nor;
} // namespace test

namespace openosc {
bool NorFlash::initialize() {
    if (test::nor.silent) return fail("NOR NOT RESPONDING");
    geometry_ = {0xef4018, test::RamNor::Capacity, 256, 4096, true, false};
    error_ = nullptr;
    return true;
}
bool NorFlash::fail(const char* message) { error_ = message; return false; }
bool NorFlash::ready(uint32_t) { return true; }
bool NorFlash::restoreLegacyAddressing() { return true; }
bool NorFlash::read(uint32_t address, void* data, size_t size) {
    if (test::nor.silent) return fail("NOR NOT RESPONDING");
    if (address > geometry_.capacity || size > geometry_.capacity - address) return fail("NOR READ OUT OF RANGE");
    std::memcpy(data, &test::nor.bytes[address], size);
    return true;
}
bool NorFlash::matches(uint32_t address, const uint8_t* data, uint32_t size, bool& identical) {
    if (test::nor.silent) return fail("NOR NOT RESPONDING");
    if (address > geometry_.capacity || size > geometry_.capacity - address) return fail("NOR READ OUT OF RANGE");
    identical = !std::memcmp(&test::nor.bytes[address], data, size);
    return true;
}
bool NorFlash::eraseSector(uint32_t address) {
    if (test::nor.silent) return fail("NOR NOT RESPONDING");
    if ((address & 4095) || address >= geometry_.capacity) return fail("NOR ERASE OUT OF RANGE");
    bool half;
    const bool whole = test::nor.operation(half);
    if (whole || half) std::memset(&test::nor.bytes[address], 0xff, whole ? 4096 : 2048);
    if (whole) ++test::nor.erases;
    if (norWear && !test::nor.cut) norWear->erased(address, test::nor.eraseMs, whole); // As nor_io.cpp; none at a cut.
    return whole || fail("NOR POWER CUT");
}
bool NorFlash::programPage(uint32_t address, const uint8_t* data, uint16_t size) {
    if (test::nor.silent) return fail("NOR NOT RESPONDING");
    if ((address & 255) + size > 256 || address >= geometry_.capacity || !data || !size)
        return fail("NOR PROGRAM OUT OF RANGE");
    bool half;
    const bool whole = test::nor.operation(half);
    if (whole || half)
        for (uint16_t i = 0; i < (whole ? size : size / 2); ++i) test::nor.bytes[address + i] &= data[i];
    if (!whole) return fail("NOR POWER CUT");
    bool identical;
    return matches(address, data, size, identical) && (identical || fail("NOR WRITE VERIFY FAILED"));
}
bool NorFlash::writeSector(uint32_t address, const uint8_t* data, bool forceErase) {
    if ((address & 4095) || address >= geometry_.capacity || !data) return fail("NOR WRITE OUT OF RANGE");
    bool identical;
    if (!forceErase && matches(address, data, 4096, identical) && identical) return true;
    if (!eraseSector(address)) return false;
    for (unsigned offset = 0; offset < 4096; offset += 256) {
        bool erased = true;
        for (unsigned i = 0; i < 256; ++i) if (data[offset + i] != 0xff) { erased = false; break; }
        if (!erased && !programPage(address + offset, data + offset, 256)) return false;
    }
    return true;
}
void Watchdog::progress() {}
} // namespace openosc
