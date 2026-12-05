#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/layout.hpp"
#include <algorithm>
#include <cstring>

namespace openosc::fat {
bool Checker::directorySector(uint32_t sector, unsigned entries, bool root, unsigned depth, bool repair, bool& ended) {
    const auto& g = volume_.geometry();
    if (!volume_.read(sector, buffer_)) return false;
    observer_.checkpoint(); // A large directory tree can read many sectors between phase reports.
    if (!repair) fingerprint_.update(buffer_, g.sectorBytes);
    bool changed = false;
    for (unsigned i = 0; i < entries; ++i) {
        uint8_t entry[32];
        std::memcpy(entry, buffer_ + i * 32, sizeof entry);
        bool erased = true;
        for (uint8_t value : entry) if (value != 0xff) erased = false;
        if (erased) {
            if (!repair) { ++report_.erasedEntries; freeRootEntries_ += root; }
            else { std::memset(buffer_ + i * 32, 0, 32); buffer_[i * 32] = 0xe5; changed = true; }
            continue;
        }
        if (!entry[0]) ended = true;
        if (ended || entry[0] == 0xe5) { if (!repair) freeRootEntries_ += root; continue; }
        if (entry[11] == 0x0f) continue;
        const uint8_t attr = entry[11];
        const uint32_t cluster = Volume::u16(entry + 26)
            | (g.bits == 32 ? uint32_t(Volume::u16(entry + 20)) << 16 : 0);
        const uint32_t size = Volume::u32(entry + 28);
        if ((attr & 0xc0) || (attr & 0x18) == 0x18) { if (!repair) ++report_.invalidEntries; continue; }
        if (attr & 8) {
            if (!root || cluster || size) { if (!repair) ++report_.invalidEntries; continue; }
            if (!repair) {
                if (hasLabel_ && std::memcmp(label_, entry, 11)) ++report_.invalidEntries;
                std::memcpy(label_, entry, 11); hasLabel_ = true;
                labelSector_ = sector;
            }
            continue;
        }
        bool dot = entry[0] == '.';
        for (unsigned j = entry[1] == '.' ? 2 : 1; j < 11; ++j) dot &= entry[j] == ' ';
        if (entry[0] == '.' && (!dot || !(attr & 16) || root)) {
            if (!repair) ++report_.invalidEntries;
            continue;
        }
        uint8_t name[11];
        if (root && shortName(storage::Layout::Root, name) && !std::memcmp(entry, name, 11)) {
            hasRoot_ = true; // File or folder; only a folder's place matters to healRoot().
            if (attr & 16) { rootEntrySector_ = sector; rootSlot_ = i; }
        }
        if (attr & 16) {
            if (size) {
                if (!repair) ++report_.directorySizes;
                else { Volume::put32(buffer_ + i * 32 + 28, 0); changed = true; }
            }
            if (dot) continue;
            if (!g.validCluster(cluster)) { if (!repair) ++report_.chainErrors; continue; }
            if (changed && !volume_.write(sector, buffer_)) return false;
            changed = false;
            if (!directory(cluster, false, depth + 1, repair) || !volume_.read(sector, buffer_)) return false;
        } else {
            // A chain longer than the size: a cut before FatFs's f_sync wrote the size. A temporary file
            // (a capture, screenshot or CSV on its way) keeps all it wrote; any other is cut back to its
            // size, as nothing past it was ever committed. Shorter than the size: data is missing.
            const uint32_t expected = (uint64_t(size) + g.clusterBytes() - 1) / g.clusterBytes();
            uint32_t count;
            if (!repair) {
                ++report_.files;
                if (!claim(cluster, count)) return false;
                if (count > expected) ++report_.longChains;
                else if (count < expected) ++report_.chainErrors;
            } else if (!chainClusters(cluster, count)) {
                return false;
            } else if (count > expected) {
                uint8_t* fixed = buffer_ + i * 32;
                const uint64_t chainBytes = uint64_t(count) * g.clusterBytes();
                if (!std::memcmp(entry + 8, "TMP", 3)) Volume::put32(fixed + 28, uint32_t(std::min<uint64_t>(chainBytes, 0xffffffffu)));
                else if (!expected) { std::memset(fixed + 20, 0, 2); std::memset(fixed + 26, 0, 2); } // No cluster.
                else if (!endChain(cluster, expected)) return false;
                changed = true;
            }
        }
    }
    return !changed || volume_.write(sector, buffer_);
}
// The chain from `cluster` ends after `keep` clusters (in every FAT copy the volume keeps); the rest is
// left unreachable for repairAllocation().
bool Checker::endChain(uint32_t cluster, uint32_t keep) {
    const auto& g = volume_.geometry();
    for (uint32_t i = 1; i < keep; ++i) if (!volume_.entry(cluster, cluster)) return false;
    for (unsigned copy = 0; copy < g.copies; ++copy) {
        if (!g.mirrored && copy != g.activeFat) continue;
        if (!volume_.setEntry(copy, cluster, 0x0fffffff)) return false;
    }
    return volume_.flush();
}
bool Checker::directory(uint32_t cluster, bool root, unsigned depth, bool repair) {
    const auto& g = volume_.geometry();
    if (depth > 24) return fail("DIRECTORY DEPTH LIMIT EXCEEDED");
    uint32_t count = 0;
    if (!repair) {
        ++report_.directories;
        const uint32_t errors = report_.chainErrors;
        if ((g.bits == 32 || !root) && !claim(cluster, count)) return false;
        if (errors != report_.chainErrors) return true;
    }
    bool ended = false;
    if (root && g.bits != 32) {
        for (unsigned s = 0; s < g.rootSectors; ++s) {
            unsigned entries = g.rootEntries - s * (g.sectorBytes / 32);
            if (entries > g.sectorBytes / 32) entries = g.sectorBytes / 32;
            if (!directorySector(g.rootSector + s, entries, true, depth, repair, ended)) return false;
        }
        return true;
    }
    for (uint32_t steps = 0; steps < g.clusters && g.validCluster(cluster); ++steps) {
        for (unsigned s = 0; s < g.clusterSectors; ++s)
            if (!directorySector(g.clusterSector(cluster) + s, g.sectorBytes / 32, root, depth, repair, ended)) return false;
        if (!volume_.entry(cluster, cluster)) return false;
        if (cluster >= g.eoc()) return true;
    }
    return fail("INVALID DIRECTORY CHAIN");
}
}
