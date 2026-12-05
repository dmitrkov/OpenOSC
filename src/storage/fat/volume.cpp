#include "openosc/storage/fat/volume.hpp"
#include <cstring>

namespace openosc::fat {
void Volume::put32(uint8_t* p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = value >> (8 * i);
}
bool Volume::fail(const char* message) { error_ = message; return false; }
bool Volume::read(uint32_t sector, uint8_t* data) {
    return (sector < disk_.sectorCount() && disk_.read(sector, data)) || fail("FAT SECTOR READ FAILED");
}
bool Volume::write(uint32_t sector, const uint8_t* data) {
    if (sector < geometry_.start || sector - geometry_.start >= geometry_.sectors)
        return fail("WRITE OUTSIDE FAT VOLUME REJECTED");
    const char* before = disk_.error();
    if (!disk_.write(sector, data)) {
        const char* reason = disk_.error(); // Only a reason this write gave: an older one would mislead.
        return fail(reason && reason != before ? reason : "FAT WRITE FAILED");
    }
    if (!disk_.sync() || !disk_.read(sector, verify_)
        || std::memcmp(data, verify_, disk_.sectorSize())) return fail("FAT WRITE VERIFY FAILED");
    return true;
}
bool Volume::flush() {
    if (!dirty_) return true;
    if (!write(cachedSector_, cache_)) return false;
    dirty_ = false;
    return true;
}
bool Volume::finish() { return flush() && (disk_.sync() || fail("FAT SYNC FAILED")); }
// Its 2 bytes in two erase blocks of some kept copy: a block is what one write makes whole (a volume of
// 512-byte sectors gathers 8 of them in the block cache).
bool Volume::splitEntry(uint32_t cluster) const {
    const auto& g = geometry_;
    const uint32_t erase = disk_.eraseBlockSize();
    if (g.bits != 12 || !erase) return false;
    for (unsigned copy = 0; copy < g.copies; ++copy) {
        if (!g.mirrored && copy != g.activeFat) continue;
        const uint64_t at = uint64_t(g.fatStart(copy)) * g.sectorBytes + cluster + cluster / 2;
        if (at % erase == erase - 1u) return true;
    }
    return false;
}
bool Volume::halfMarked(uint32_t cluster, uint32_t value) const {
    return splitEntry(cluster) && value == HalfMark && HalfMark >= geometry_.clusters + 2;
}
bool Volume::reserveSplitEntries(unsigned& marked) {
    marked = 0;
    const auto& g = geometry_;
    // FAT16/32 entries are 2 or 4 bytes at even offsets: never split. Where HalfMark could be a real link,
    // a cut mark could not be told from one: nothing is marked there.
    if (g.bits != 12 || HalfMark < g.clusters + 2) return true;
    for (uint32_t cluster = 2; cluster < g.clusters + 2; ++cluster) {
        if (!splitEntry(cluster)) continue;
        uint32_t value;
        if (!entry(cluster, value)) return false;
        if (value && !halfMarked(cluster, value)) continue; // In use, or already bad.
        // The mark is a two-sector write too: the second sector's half first (HalfMark: 0x000 -> 0xF00
        // changes only that sector), then the first's (0xF00 -> 0xFF7). A cut between them leaves HalfMark.
        if (!value && (!setKept(cluster, HalfMark) || !flush())) return false;
        if (!setKept(cluster, g.bad()) || !flush()) return false;
        ++marked;
    }
    return !marked || finish();
}
bool Volume::setKept(uint32_t cluster, uint32_t value) {
    for (unsigned copy = 0; copy < geometry_.copies; ++copy) {
        if (!geometry_.mirrored && copy != geometry_.activeFat) continue;
        if (!setEntry(copy, cluster, value)) return false;
    }
    return true;
}
bool Volume::load(uint32_t sector) {
    if (sector == cachedSector_) return true;
    if (!flush() || !read(sector, cache_)) return false;
    cachedSector_ = sector;
    return true;
}
bool Volume::byte(uint32_t address, uint8_t& value) {
    if (!load(address / geometry_.sectorBytes)) return false;
    value = cache_[address % geometry_.sectorBytes];
    return true;
}
bool Volume::put(uint32_t address, uint8_t value) {
    if (!load(address / geometry_.sectorBytes)) return false;
    auto& target = cache_[address % geometry_.sectorBytes];
    if (target != value) { target = value; dirty_ = true; }
    return true;
}
bool Volume::isolatedFatSector(unsigned copy, uint32_t offset) const {
    const uint32_t eraseBytes = disk_.eraseBlockSize();
    const uint32_t sectorBytes = geometry_.sectorBytes;
    if (!eraseBytes || eraseBytes % sectorBytes) return false;
    const uint32_t perBlock = eraseBytes / sectorBytes;
    const uint32_t start = geometry_.fatStart(copy);
    const uint32_t block = ((start + offset) / perBlock) * perBlock;
    return block >= start && (block - start) + perBlock <= geometry_.fatSectors;
}
void Volume::source(FatSource source, const uint8_t* mismatch, const uint8_t* erasedActive, uint32_t sectors) {
    const bool mapped = source != FatSource::Active && mismatch && erasedActive && geometry_.copies == 2 && geometry_.mirrored;
    source_ = mapped ? source : FatSource::Active;
    mismatch_ = mapped ? mismatch : nullptr;
    erasedActive_ = mapped ? erasedActive : nullptr;
    mapSectors_ = mapped ? sectors : 0;
}
// A byte of the active FAT, or of the same place in the other copy where source() says so. FAT12 entries
// that straddle two sectors take each byte from its own sector's source.
uint32_t Volume::sourced(uint32_t address) const {
    if (source_ == FatSource::Active) return address;
    const uint32_t bytes = geometry_.sectorBytes, active = geometry_.fatStart(geometry_.activeFat);
    const uint32_t sector = address / bytes - active;
    if (sector >= mapSectors_ || sector >= geometry_.fatSectors || !(mismatch_[sector / 8] & (1U << (sector & 7))))
        return address;
    const bool erasedIsActive = erasedActive_[sector / 8] & (1U << (sector & 7));
    if ((source_ == FatSource::Intact) != erasedIsActive) return address; // This side is the one asked for.
    const uint32_t span = geometry_.fatSectors * bytes;
    return geometry_.activeFat ? address - span : address + span; // Two copies: the other one.
}
bool Volume::entry(uint32_t cluster, uint32_t& value) {
    if (cluster >= geometry_.clusters + 2) return fail("FAT CLUSTER OUT OF RANGE");
    const uint32_t width = geometry_.bits == 32 ? 4 : 2;
    const uint32_t offset = geometry_.bits == 12 ? cluster + cluster / 2 : cluster * width;
    const uint32_t address = geometry_.fatStart(geometry_.activeFat) * geometry_.sectorBytes + offset;
    value = 0;
    for (unsigned i = 0; i < width; ++i) {
        uint8_t b;
        if (!byte(sourced(address + i), b)) return false;
        value |= uint32_t(b) << (8 * i);
    }
    if (geometry_.bits == 12) value = (value >> ((cluster & 1) ? 4 : 0)) & 0xfff;
    if (geometry_.bits == 32) value &= 0x0fffffff;
    return true;
}
bool Volume::setEntry(unsigned copy, uint32_t cluster, uint32_t value) {
    if (copy >= geometry_.copies || cluster >= geometry_.clusters + 2) return fail("INVALID FAT WRITE");
    const unsigned width = geometry_.bits == 32 ? 4 : 2;
    const uint32_t offset = geometry_.bits == 12 ? cluster + cluster / 2 : cluster * width;
    const uint32_t address = geometry_.fatStart(copy) * geometry_.sectorBytes + offset;
    uint32_t old = 0;
    for (unsigned i = 0; i < width; ++i) {
        uint8_t b;
        if (!byte(address + i, b)) return false;
        old |= uint32_t(b) << (8 * i);
    }
    if (geometry_.bits == 12) value = cluster & 1 ? (old & 15) | ((value & 0xfff) << 4) : (old & 0xf000) | (value & 0xfff);
    if (geometry_.bits == 32) value = (old & 0xf0000000) | (value & 0x0fffffff);
    for (unsigned i = 0; i < width; ++i) if (!put(address + i, value >> (8 * i))) return false;
    return true;
}
}
