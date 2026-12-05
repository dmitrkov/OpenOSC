#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/layout.hpp"
#include <cstdio>
#include <cstring>

// Lost clusters as chains and trees: which ones repair links back into the root, under which name. The
// orphan bitmap that allocation() leaves is narrowed in place to the tops of those trees. Before repair
// may write, check() walks the tree as if the tops were already linked: any chain or entry error there, or
// any lost cluster left over besides empty folders, makes the damage ambiguous (blocked).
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
bool erased(const uint8_t* entry) {
    for (unsigned i = 0; i < 32; ++i) if (entry[i] != 0xff) return false;
    return true;
}
void deleted(uint8_t* entry) { std::memset(entry, 0, 32); entry[0] = 0xe5; } // As the repair walk writes one.
// An entry that names a file or folder: not free, erased, a long name part, the label or a dot entry.
bool live(const uint8_t* entry) {
    return entry[0] && entry[0] != 0xe5 && entry[0] != '.' && entry[11] != 0x0f && !(entry[11] & 8) && !erased(entry);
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
            observer_.checkpoint();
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
bool Checker::chainClusters(uint32_t cluster, uint32_t& count) {
    const auto& g = volume_.geometry();
    for (count = 0; g.validCluster(cluster) && count < g.clusters; ++count)
        if (!volume_.entry(cluster, cluster)) return false;
    return true;
}
// Only the first cluster of each lost chain stays marked. Walking on from a marked cluster clears it; a
// marked cluster below `c` started its own walk already, so the rest is done. Reaching an unmarked cluster
// means a lost chain joins another chain or loops (FatFs never does either), and a chain that ends in a
// bad or reserved value is broken: damage to the FAT itself, left to a PC repair.
bool Checker::narrow() {
    const auto& g = volume_.geometry();
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        if (!(c & 255)) observer_.checkpoint();
        if (!marked(c)) continue;
        for (uint32_t current = c, next, steps = 0; steps < g.clusters; ++steps, current = next) {
            if (!volume_.entry(current, next)) return false;
            if (next >= g.eoc()) break;
            if (!g.validCluster(next) || !marked(next)) { ++report_.chainErrors; break; }
            mark(next, false);
            if (next < c) break;
        }
    }
    return true;
}
// A lost folder's entries: each lost chain it names is linked through it, not a top. A child below `top`
// was a top candidate before, so its own entries were adopted then; above `top`, they are adopted now.
// Clearing each cluster once also ends a loop of folders.
bool Checker::adopt(uint32_t cluster, uint32_t top, unsigned depth) {
    const auto& g = volume_.geometry();
    if (depth > MaxDepth) { ++report_.chainErrors; return true; }
    for (uint32_t steps = 0; steps < g.clusters && g.validCluster(cluster); ++steps) {
        for (unsigned s = 0; s < g.clusterSectors; ++s) {
            const uint32_t sector = g.clusterSector(cluster) + s;
            if (!volume_.read(sector, buffer_)) return false;
            observer_.checkpoint();
            for (unsigned i = 0; i < g.sectorBytes / 32u; ++i) {
                const uint8_t* entry = buffer_ + i * 32;
                if (!entry[0]) return true;
                const uint32_t child = start(entry, g.bits);
                if (!live(entry) || !g.validCluster(child) || !marked(child)) continue;
                mark(child, false);
                if ((entry[11] & 16) && child > top
                    && (!adopt(child, top, depth + 1) || !volume_.read(sector, buffer_))) return false;
            }
        }
        if (!volume_.entry(cluster, cluster)) return false;
    }
    return true;
}
// The marks left after adoption: each a top to link back, or a lost empty folder to free.
bool Checker::tops() {
    const auto& g = volume_.geometry();
    topCount_ = emptyClusters_ = openoscTop_ = 0;
    unsigned candidates = 0;
    Head head;
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        if (!marked(c)) continue;
        if (!inspect(c, head)) return false;
        if (head.directory && !head.live) {
            uint32_t count;
            if (!chainClusters(c, count)) return false;
            emptyClusters_ += count;
            continue;
        }
        if (topCount_ < MaxTops) tops_[topCount_] = c;
        ++topCount_;
        if (!head.directory) ++report_.lostFiles;
        else {
            ++report_.lostDirectories;
            if (!head.parent && head.layout >= 2 && !candidates++) openoscTop_ = c;
        }
    }
    // Two lost trees that both look like /openosc: which one it is stays a decision for a PC.
    report_.restoresOpenosc = !hasRoot_ && candidates == 1;
    report_.rootMissing = !hasRoot_ && report_.lostDirectories;
    return true;
}
bool Checker::orphans() {
    const auto& g = volume_.geometry();
    topCount_ = emptyClusters_ = 0;
    if (!report_.lostClusters) return true;
    if (!narrow()) return false;
    Head head;
    for (uint32_t c = 2; c < g.clusters + 2; ++c) {
        if (marked(c) && (!inspect(c, head) || (head.directory && !adopt(c, c, 1)))) return false;
    }
    if (!tops()) return false;
    if (report_.blocked() || topCount_ > MaxTops) return true;
    // The tree as relink() would leave it, before anything is written. A read failure ends the check;
    // a walk the tree refuses (a broken folder chain, the depth limit) is damage like any other.
    const Report found = report_;
    const bool root = hasRoot_, label = hasLabel_;
    report_ = {};
    const bool walked = traverse(true);
    if (!walked && volume_.error()) return false;
    const bool clean = walked && !report_.chainErrors && !report_.invalidEntries && report_.lostClusters == emptyClusters_;
    report_ = found;
    hasRoot_ = root; hasLabel_ = label;
    error_ = nullptr;
    if (!clean) ++report_.chainErrors;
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
// Into the first free root entry: deleted, never used, or erased (the repair walk marks those deleted).
bool Checker::place(const uint8_t* entry) {
    uint32_t sector;
    for (uint32_t index = 0; rootSector(index, sector); ++index) {
        if (!volume_.read(sector, buffer_)) return false;
        for (unsigned i = 0; i < volume_.geometry().sectorBytes / 32u; ++i) {
            uint8_t* slot = buffer_ + i * 32;
            if (slot[0] && slot[0] != 0xe5 && !erased(slot)) continue;
            // At the directory's end: what follows in this sector stays the end, whatever a cut left.
            if (!slot[0]) std::memset(slot + 32, 0, (volume_.geometry().sectorBytes / 32u - i - 1) * 32);
            std::memcpy(slot, entry, 32);
            return volume_.write(sector, buffer_);
        }
    }
    return fail("ROOT DIRECTORY FULL. REPAIR ON PC.");
}
// A root entry for the lost folder at `cluster`: its own "." entry's times; its ".." made to name the root.
bool Checker::folderEntry(uint32_t cluster, uint8_t* entry) {
    const auto& g = volume_.geometry();
    const uint32_t sector = g.clusterSector(cluster);
    if (!volume_.read(sector, buffer_)) return false;
    std::memcpy(entry + 13, buffer_ + 13, 13);
    entry[11] = 16;
    setStart(entry, cluster);
    if (!dotEntry(buffer_ + 32, 2) || !start(buffer_ + 32, g.bits)) return true;
    setStart(buffer_ + 32, 0);
    return volume_.write(sector, buffer_);
}
// /openosc's root entry for the lost tree at `cluster`, as f_mkdir("/openosc") made it: the 8.3 name
// with FatFs's lower-case base name flag.
bool Checker::openoscEntry(uint32_t cluster, uint8_t* entry) {
    shortName(storage::Layout::Root, entry);
    entry[12] = 0x08;
    return folderEntry(cluster, entry);
}
// `entry` into the first free root entry outside the label's sector: deleted, erased, or past the end
// (the first never used entry ends a FatFs directory, so all after it are free). `move`: the old
// /openosc entry (rootEntrySector_, rootSlot_) goes. While the end lies in the label's sector before
// the target, the new entry stays unseen until that sector is written: then that write deletes the old
// entry and opens the end in one go. Otherwise the old entry goes first. A cut between the two writes
// leaves one entry or none (a lost /openosc the next start links back), never two for one tree.
bool Checker::linkOutsideLabel(const uint8_t* entry, bool move, bool& outside) {
    const auto& g = volume_.geometry();
    const unsigned perSector = g.sectorBytes / 32u;
    // The first free entry before the label's sector and the first after it. While the directory ends
    // in the label's sector, the one after it is unseen until that sector is written: the safer place,
    // also when the one before is free (after the 2026-12-05 cut, an erased first sector).
    struct Slot { uint32_t sector = 0; unsigned index = 0; bool found = false; } before, after;
    bool ended = false, endedInLabel = false, labelSeen = false;
    uint32_t sector = 0;
    for (uint32_t index = 0; !after.found && rootSector(index, sector); ++index) {
        if (!volume_.read(sector, buffer_)) return false;
        const bool label = hasLabel_ && sector == labelSector_;
        for (unsigned i = 0; i < perSector; ++i) {
            const uint8_t* e = buffer_ + i * 32;
            const bool free = ended || !e[0] || e[0] == 0xe5 || erased(e);
            Slot& slot = labelSeen ? after : before;
            if (free && !label && !slot.found) slot = {sector, i, true};
            if (!e[0] && !ended) { ended = true; endedInLabel = label; }
        }
        labelSeen |= label;
    }
    // No room outside: a lost /openosc goes back anywhere (better than lost); an entry in place stays.
    outside = before.found || after.found;
    if (!outside) return move || place(entry);
    const bool hidden = endedInLabel && after.found;
    const Slot target = hidden || !before.found ? after : before;
    // The label's sector: the old entry deleted, and with a hidden target its end opened: every entry
    // from the end on deleted (0xE5), so bytes a cut left past the end never read as entries.
    const auto rewriteLabel = [&]() {
        if (!volume_.read(labelSector_, buffer_)) return false;
        bool past = false;
        for (unsigned i = 0; i < perSector; ++i) {
            uint8_t* e = buffer_ + i * 32;
            past |= hidden && !e[0];
            if (past || erased(e)) deleted(e);
        }
        if (move && rootEntrySector_ == labelSector_) buffer_[rootSlot_ * 32] = 0xe5;
        return volume_.write(labelSector_, buffer_);
    };
    if (move && !hidden && !rewriteLabel()) return false;
    const unsigned slot = target.index;
    if (!volume_.read(target.sector, buffer_)) return false;
    const bool pastEnd = hidden || !buffer_[slot * 32];
    for (unsigned i = 0; i < perSector; ++i) {
        uint8_t* e = buffer_ + i * 32;
        if (i > slot && pastEnd) std::memset(e, 0, 32); // Exactly one end after the entry, nothing stale.
        else if (erased(e)) deleted(e);
    }
    std::memcpy(buffer_ + slot * 32, entry, 32);
    if (!volume_.write(target.sector, buffer_)) return false;
    return !hidden || rewriteLabel();
}
bool Checker::healRoot(RootHeal& result) {
    result = RootHeal::None;
    if (!check()) return false;
    const auto& r = report_;
    // Damaged only when /openosc itself is in question: other chain errors (a cut write) leave the
    // volume usable as before, and nothing is linked or moved on a FAT in question.
    if (r.rootMissing && (r.blocked() || !r.restoresOpenosc)) { result = RootHeal::Damaged; return true; }
    if (r.blocked() || (!r.restoresOpenosc && !r.rootBesideLabel)) return true;
    uint8_t entry[32]{};
    if (r.restoresOpenosc) {
        if (!openoscEntry(openoscTop_, entry)) return false;
    } else {
        if (!volume_.read(rootEntrySector_, buffer_)) return false;
        std::memcpy(entry, buffer_ + rootSlot_ * 32, 32);
    }
    // Set before the writes: a caller that sees false with a result knows they may have begun.
    result = r.restoresOpenosc ? RootHeal::Restored : RootHeal::Moved;
    bool outside;
    if (!linkOutsideLabel(entry, !r.restoresOpenosc, outside) || !volume_.finish()) return false;
    if (!outside && !r.restoresOpenosc) result = RootHeal::None;
    return true;
}
bool Checker::relink() {
    const auto& g = volume_.geometry();
    unsigned found = 0, file = 0;
    for (uint32_t i = 0; i < topCount_; ++i) {
        const uint32_t c = tops_[i];
        Head head;
        if (!inspect(c, head)) return false;
        uint8_t entry[32]{};
        if (c == openoscTop_ && report_.restoresOpenosc) {
            bool outside;
            if (!openoscEntry(c, entry) || !linkOutsideLabel(entry, false, outside)) return false;
            observer_.progress("LINKING LOST DATA", i + 1, topCount_);
            continue;
        }
        for (bool taken = true; taken;) {
            char name[12];
            if (head.directory ? found > 999 : file > 9999) return fail("TOO MANY LOST ITEMS. REPAIR ON PC.");
            if (head.directory) std::snprintf(name, sizeof name, "FOUND   %03u", found++);
            else std::snprintf(name, sizeof name, "FILE%04uCHK", file++);
            std::memcpy(entry, name, 11);
            if (!rootHas(entry, taken)) return false;
        }
        if (head.directory) {
            if (!folderEntry(c, entry)) return false;
        } else {
            uint32_t count;
            if (!chainClusters(c, count)) return false;
            const uint64_t bytes = uint64_t(count) * g.clusterBytes();
            if (bytes > 0xffffffffu) return fail("LOST FILE TOO LARGE. REPAIR ON PC.");
            entry[11] = 0x20;
            Volume::put32(entry + 28, uint32_t(bytes));
        }
        setStart(entry, c);
        if (!place(entry)) return false;
        observer_.progress("LINKING LOST DATA", i + 1, topCount_);
    }
    return true;
}
} // namespace openosc::fat
