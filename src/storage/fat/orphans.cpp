#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/layout.hpp"
#include <cstdio>
#include <cstring>

// Lost clusters as chains and trees: which ones repair links back into the root, under which name. The
// orphan bitmap that allocation() leaves is narrowed in place to the tops of those trees, so this needs no
// memory beyond the check's own.
namespace openosc::fat {
namespace {
constexpr unsigned MaxDepth = 24; // As the tree walk (directories.cpp).
uint32_t start(const uint8_t* entry, unsigned bits) {
    return Volume::u16(entry + 26) | (bits == 32 ? uint32_t(Volume::u16(entry + 20)) << 16 : 0);
}
void setStart(uint8_t* entry, uint32_t cluster) {
    entry[26] = uint8_t(cluster); entry[27] = uint8_t(cluster >> 8);
    entry[20] = uint8_t(cluster >> 16); entry[21] = uint8_t(cluster >> 24);
}
// An entry that names a file or folder: not free, erased, a long name part, the label or a dot entry.
bool live(const uint8_t* entry) {
    if (!entry[0] || entry[0] == 0xe5 || entry[0] == '.' || entry[11] == 0x0f || (entry[11] & 8)) return false;
    for (unsigned i = 0; i < 32; ++i) if (entry[i] != 0xff) return true;
    return false;
}
bool dotEntry(const uint8_t* entry, unsigned dots) {
    for (unsigned i = 0; i < 11; ++i) if (entry[i] != (i < dots ? '.' : ' ')) return false;
    return entry[11] & 16;
}
} // namespace

bool Checker::shortName(const char* path, uint8_t* name) {
    const char* base = std::strrchr(path, '/');
    base = base ? base + 1 : path;
    const size_t length = std::strlen(base);
    if (!length || length > 8) return false;
    std::memset(name, ' ', 11);
    for (size_t i = 0; i < length; ++i) {
        const char c = base[i];
        if (c == '.' || c == ' ') return false;
        name[i] = c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
    }
    return true;
}
bool Checker::inspect(uint32_t cluster, Head& head) {
    const auto& g = volume_.geometry();
    head = {};
    if (!volume_.read(g.clusterSector(cluster), buffer_)) return false;
    if (!dotEntry(buffer_, 1) || start(buffer_, g.bits) != cluster) return true; // A file's data.
    head.directory = true;
    if (dotEntry(buffer_ + 32, 2)) head.parent = start(buffer_ + 32, g.bits);
    for (uint32_t steps = 0; steps < g.clusters && g.validCluster(cluster); ++steps) {
        for (unsigned s = 0; s < g.clusterSectors; ++s) {
            if (!volume_.read(g.clusterSector(cluster) + s, buffer_)) return false;
            for (unsigned i = 0; i < g.sectorBytes / 32u; ++i) {
                const uint8_t* entry = buffer_ + i * 32;
                if (!entry[0]) return true;
                if (!live(entry)) continue;
                head.live = true;
                if (!(entry[11] & 16)) continue;
                for (const auto& folder : storage::Layout::Directories) {
                    uint8_t name[11];
                    if (folder.path != storage::Layout::Root && shortName(folder.path, name) && !std::memcmp(entry, name, 11))
                        ++head.layout;
                }
            }
        }
        if (!volume_.entry(cluster, cluster)) return false;
    }
    return true;
}
// Every lost chain or folder that a lost folder lists is linked through that folder: not a top.
bool Checker::adopt(uint32_t cluster, unsigned depth) {
    const auto& g = volume_.geometry();
    if (depth > MaxDepth) return fail("DIRECTORY DEPTH LIMIT EXCEEDED");
    for (uint32_t steps = 0; steps < g.clusters && g.validCluster(cluster); ++steps) {
        for (unsigned s = 0; s < g.clusterSectors; ++s) {
            const uint32_t sector = g.clusterSector(cluster) + s;
            if (!volume_.read(sector, buffer_)) return false;
            for (unsigned i = 0; i < g.sectorBytes / 32u; ++i) {
                const uint8_t* entry = buffer_ + i * 32;
                if (!entry[0]) return true;
                const uint32_t child = start(entry, g.bits);
                if (!live(entry) || !g.validCluster(child) || !marked(child)) continue;
                mark(child, false);
                // Each lost cluster is cleared once, so a folder that lists an ancestor cannot loop.
                if ((entry[11] & 16) && (!adopt(child, depth + 1) || !volume_.read(sector, buffer_))) return false;
            }
        }
        if (!volume_.entry(cluster, cluster)) return false;
    }
    return true;
}
bool Checker::orphans() {
    const auto& g = volume_.geometry();
    if (!report_.lostClusters) return true;
    // While the bitmap still holds every lost cluster: one whose FAT entry leads into a live chain joins
    // two chains, which FatFs never does. Damage to the FAT itself: neither link it back nor free it.
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        uint32_t next;
        if (!marked(c)) continue;
        if (!volume_.entry(c, next)) return false;
        if (g.validCluster(next) && !marked(next)) ++report_.chainErrors;
    }
    // A lost cluster that another lost cluster's FAT entry points to is a link inside a chain: only the
    // first cluster of each lost chain stays marked.
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        if (!marked(c)) continue;
        uint32_t next = c;
        for (uint32_t steps = 0; steps < g.clusters; ++steps) {
            if (!volume_.entry(next, next)) return false;
            if (!g.validCluster(next) || !marked(next)) break;
            mark(next, false);
        }
    }
    Head head;
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        if (marked(c) && (!inspect(c, head) || (head.directory && !adopt(c, 0)))) return false;
    }
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        if (!marked(c)) continue;
        if (!inspect(c, head)) return false;
        if (!head.directory) ++report_.lostFiles;
        else if (head.live) {
            ++report_.lostDirectories;
            report_.restoresOpenosc |= !hasRoot_ && !head.parent && head.layout >= 2;
        }
    }
    return true;
}
// The n-th sector of the root directory; false past its end.
bool Checker::rootSector(uint32_t index, uint32_t& sector) {
    const auto& g = volume_.geometry();
    if (g.bits != 32) {
        sector = g.rootSector + index;
        return index < g.rootSectors;
    }
    uint32_t cluster = g.rootCluster;
    for (uint32_t steps = index / g.clusterSectors; steps; --steps) {
        if (!volume_.entry(cluster, cluster) || !g.validCluster(cluster)) return false;
    }
    sector = g.clusterSector(cluster) + index % g.clusterSectors;
    return g.validCluster(cluster);
}
bool Checker::rootHas(const uint8_t* name, bool& has) {
    has = false;
    uint32_t sector;
    for (uint32_t index = 0; rootSector(index, sector); ++index) {
        if (!volume_.read(sector, buffer_)) return false;
        for (unsigned i = 0; i < volume_.geometry().sectorBytes / 32u; ++i) {
            const uint8_t* entry = buffer_ + i * 32;
            if (!entry[0]) return true;
            if (live(entry) && !std::memcmp(entry, name, 11)) { has = true; return true; }
        }
    }
    return true;
}
// Into the first free root entry, as FatFs allocates one (a deleted or never used entry).
bool Checker::place(const uint8_t* entry) {
    uint32_t sector;
    for (uint32_t index = 0; rootSector(index, sector); ++index) {
        if (!volume_.read(sector, buffer_)) return false;
        for (unsigned i = 0; i < volume_.geometry().sectorBytes / 32u; ++i) {
            if (buffer_[i * 32] && buffer_[i * 32] != 0xe5) continue;
            std::memcpy(buffer_ + i * 32, entry, 32);
            return volume_.write(sector, buffer_);
        }
    }
    return fail("ROOT DIRECTORY FULL. REPAIR ON PC.");
}
bool Checker::relink() {
    const auto& g = volume_.geometry();
    bool restore = report_.restoresOpenosc;
    unsigned found = 0, file = 0;
    Head head;
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        if (!marked(c)) continue;
        if (!inspect(c, head)) return false;
        if (head.directory && !head.live) continue; // Stays lost: freed after the new tree walk below.
        uint8_t entry[32]{};
        bool taken = true;
        if (head.directory && restore && !head.parent && head.layout >= 2) {
            shortName(storage::Layout::Root, entry);
            entry[12] = 0x08; // FatFs's lower-case base name: the entry f_mkdir("/openosc") made.
            restore = false;
            taken = false;
        }
        while (taken) {
            char name[12];
            if (head.directory ? found > 999 : file > 9999) return fail("TOO MANY LOST ITEMS. REPAIR ON PC.");
            if (head.directory) std::snprintf(name, sizeof name, "FOUND   %03u", found++);
            else std::snprintf(name, sizeof name, "FILE%04uCHK", file++);
            std::memcpy(entry, name, 11);
            if (!rootHas(entry, taken)) return false;
        }
        if (head.directory) {
            // The folder's own "." entry keeps its times; ".." now names the root.
            const uint32_t sector = g.clusterSector(c);
            if (!volume_.read(sector, buffer_)) return false;
            std::memcpy(entry + 13, buffer_ + 13, 13);
            entry[11] = 16;
            if (dotEntry(buffer_ + 32, 2) && start(buffer_ + 32, g.bits)) {
                setStart(buffer_ + 32, 0);
                if (!volume_.write(sector, buffer_)) return false;
            }
        } else {
            uint64_t bytes = 0;
            for (uint32_t cluster = c, steps = 0; g.validCluster(cluster) && steps < g.clusters; ++steps) {
                bytes += g.clusterBytes();
                if (!volume_.entry(cluster, cluster)) return false;
            }
            if (bytes > 0xffffffffu) return fail("LOST FILE TOO LARGE. REPAIR ON PC.");
            entry[11] = 0x20;
            Volume::put32(entry + 28, uint32_t(bytes));
        }
        setStart(entry, c);
        if (!place(entry)) return false;
        mark(c, false);
    }
    // The tree as it is now: what no entry reaches any more (the lost empty folders' clusters, never a
    // cluster a live chain shares) is the orphan set repairAllocation() frees.
    report_ = {};
    return traverse();
}
} // namespace openosc::fat
