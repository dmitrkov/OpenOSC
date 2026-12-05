#pragma once
#include "openosc/storage/fat/volume.hpp"
#include "openosc/update/crc32.hpp"

namespace openosc::fat {
struct Report {
    uint32_t files = 0, directories = 0, erasedEntries = 0, directorySizes = 0;
    uint32_t lostClusters = 0, freeClusters = 0, badClusters = 0;
    // What repair links back into the root: lost folders that hold anything (FOUND.nnn, or /openosc when
    // that is the one lost) and lost file chains (FILEnnnn.CHK). Lost empty folders are freed.
    uint32_t lostDirectories = 0, lostFiles = 0;
    // restoresOpenosc: /openosc has no root entry and exactly one lost folder is it (a child of the root
    // with its subfolders). rootMissing: no /openosc entry while lost folders remain. rootBesideLabel:
    // /openosc's entry shares the root sector with the label, the erase block the factory boot rewrites.
    bool restoresOpenosc = false, rootMissing = false, rootBesideLabel = false;
    uint32_t chainErrors = 0, invalidEntries = 0, mirrorErrors = 0;
    // Files whose chain outgrew their size: a cut before FatFs's f_sync (fork #19). Not damage.
    uint32_t longChains = 0;
    // Mismatching FAT sector pairs with an erased tail on exactly one side.
    uint32_t erasedFatSectors = 0;
    uint32_t fingerprint = 0;
    uint8_t bits = 0;
    bool dirty = false, label = false, info = false;
    // Checker::restoreMirror may copy the intact side over each erased sector (see there). The mismatch
    // still blocks every other repair until that restore is done.
    bool mirrorRestorable = false;
    bool blocked() const { return chainErrors || invalidEntries || mirrorErrors; }
    // Safe for FatFs to write (fork #19): the active FAT's tree has no chain or entry error. Copies that
    // differ (a cut while the other copy was written) still block a repair, not FatFs, which reads
    // the active one.
    bool writable() const { return !chainErrors && !invalidEntries; }
    bool needsExplicitRepair() const { return blocked() || erasedEntries || directorySizes || longChains || lostClusters || info; }
    uint32_t fixes() const { return erasedEntries + directorySizes + longChains + lostClusters + dirty + label + info; }
};
// What healRoot() did: nothing to do, /openosc linked back, its entry moved out of the label's sector,
// or nothing written because /openosc is lost and needs an explicit check (on a blocked volume, or
// with no single lost tree that is it).
enum class RootHeal : uint8_t { None, Restored, Moved, Damaged };
class Observer {
public:
    virtual void checkpoint() {} // Progress without redrawing between the scan's reported phases.
    virtual void progress(const char* phase, uint32_t done, uint32_t total) = 0;
protected:
    ~Observer() = default;
};
class Checker {
public:
    static constexpr uint32_t MaxClusters = 262144;
    // FAT sectors a mirror restore can map: a FAT32 table of MaxClusters in 512-byte sectors.
    static constexpr uint32_t MaxFatSectors = ((MaxClusters + 2) * 4 + 511) / 512;
    Checker(SectorDevice& disk, Observer& observer) : volume_(disk), observer_(observer) {}
    bool check();
    // Lost data is linked back into the root, never freed: a lost folder that holds anything as /openosc
    // (when /openosc is missing and the folder has its subfolders) or FOUND.nnn, a lost file chain as
    // FILEnnnn.CHK. Only lost empty folders are freed. Refused before any write when the root has too few
    // free entries.
    bool repair(uint32_t expectedFingerprint);
    // At every start, before anything creates /openosc: links a lost /openosc back (restoresOpenosc), or
    // moves its entry out of the label's root sector (rootBesideLabel), always into a sector the factory
    // boot does not rewrite (where none is free, a lost /openosc goes anywhere, a present one stays).
    // Writes nothing on a blocked volume; Damaged only when /openosc is in question there or no single
    // lost tree is it. A cut between its two writes leaves either entry or none, never both: the next
    // start finishes it. False with a result other than None: the writes may have begun.
    bool healRoot(RootHeal& result);
    // Host FAT drivers leave the dirty flag after a session ended without unmount, and the factory boot
    // renames the volume in the root entry only (f_setlabel), so BPB and root labels disagree. Repairs
    // exactly these two after a full check found nothing else (nothing blocked, no entries, sizes,
    // clusters or FSInfo to fix); otherwise writes nothing and leaves the volume to an explicit repair.
    // A volume that cannot be checked is left to the mount. False only when the repair failed (error()).
    bool reconcileMetadata();
    // Two mirrored FAT copies that differ only where one copy has erased sector tails: the check reads the
    // tree twice, once through each copy. It offers restore only when the intact copy is structurally
    // valid, the erased copy fails those checks, and every target erase block lies inside the erased
    // copy. This keeps one intact copy available through another power cut. After confirmation this
    // checks again, requires the same fingerprint, copies each intact sector over its erased partner with
    // a verified write, and checks the whole volume once more. Other fixes then follow the normal repair.
    bool restoreMirror(uint32_t expectedFingerprint);
    const Report& report() const { return report_; }
    const char* error() const { return error_ ? error_ : volume_.error(); }
private:
    // A lost chain's first cluster: a folder when its first entry is "." naming that cluster.
    struct Head { bool directory = false, live = false; uint32_t parent = 0; unsigned layout = 0; };
    // Lost chains and folders repair links into the root; more never fit a FAT12/16 root.
    static constexpr unsigned MaxTops = 512;
    static bool shortName(const char* path, uint8_t* name); // A path's last part as an 8.3 entry name (11 bytes).
    bool orphans();
    bool narrow();
    bool inspect(uint32_t cluster, Head& head);
    bool adopt(uint32_t cluster, uint32_t top, unsigned depth);
    bool chainClusters(uint32_t cluster, uint32_t& count);
    bool endChain(uint32_t cluster, uint32_t keep);
    bool tops();
    bool relink();
    bool rootSector(uint32_t index, uint32_t& sector);
    bool rootHas(const uint8_t* name, bool& has);
    bool place(const uint8_t* entry);
    bool folderEntry(uint32_t cluster, uint8_t* entry);
    bool openoscEntry(uint32_t cluster, uint8_t* entry);
    bool linkOutsideLabel(const uint8_t* entry, bool move, bool& outside);
    bool metadata();
    static bool erasedTail(const uint8_t* target, const uint8_t* source, uint32_t bytes);
    bool reserved();
    bool traverse(bool linked = false); // linked: as if the lost tops were already in the root.
    bool trial(FatSource source, const Report& raw, bool& blocked);
    bool mirrorCandidate() const;
    bool allocation();
    bool directory(uint32_t cluster, bool root, unsigned depth, bool repair);
    bool directorySector(uint32_t sector, unsigned entries, bool root, unsigned depth, bool repair, bool& ended);
    bool claim(uint32_t cluster, uint32_t& count);
    bool repairAllocation();
    bool repairMetadata();
    bool fail(const char* message);
    bool marked(uint32_t c) const { return bitmap_[c / 8] & (1U << (c & 7)); }
    void mark(uint32_t c, bool set);
    Volume volume_;
    Observer& observer_;
    Report report_{};
    Crc32 fingerprint_;
    const char* error_ = nullptr;
    bool hasLabel_ = false, hasRoot_ = false; // hasRoot_: the root has an OPENOSC entry, file or folder.
    uint32_t freeRootEntries_ = 0, topCount_ = 0, emptyClusters_ = 0, openoscTop_ = 0;
    // Root sectors (absolute) of the label and of /openosc's folder entry (rootSlot_ in it); 0: none.
    uint32_t labelSector_ = 0, rootEntrySector_ = 0, rootSlot_ = 0;
    uint32_t tops_[MaxTops]{};
    uint8_t label_[11]{};
    alignas(4) uint8_t buffer_[4096];
    uint8_t bitmap_[(MaxClusters + 2 + 7) / 8];
    uint8_t mismatch_[(MaxFatSectors + 7) / 8], erasedActive_[(MaxFatSectors + 7) / 8]; // Per FAT sector.
};
}
