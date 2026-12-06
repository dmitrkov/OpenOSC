#include "openosc/storage/nor_wear.hpp"
#include "openosc/platform/watchdog.hpp"
#include "openosc/storage/nor_flash.hpp"
#include "openosc/update/crc32.hpp"
#include <cstddef>
#include <cstring>

namespace openosc {
NorWear *norWear = nullptr;
namespace {
constexpr uint32_t CopyMagic = 0x3154574e; // NWT1
constexpr uint32_t LogMagic = 0x314c574e;  // NWL1
// Entries: a block's erase (its index), a slow erase (its ms), entries dropped (how many), a failed verify.
constexpr uint16_t Empty = 0xffff, SlowEntry = 0xc000, LostEntry = 0xd000, ErrorEntry = 0xe000;
constexpr uint16_t KindMask = 0xf000, MsMask = 0x0fff;
constexpr uint32_t CountBlocks = NorWear::CopyBlocks - 1, PerBlock = NorWear::BlockBytes / 4;

struct CopyHeader {
    uint32_t magic, sequence, dataCrc, total, maxErases, block, errors, slowestMs, lost, crc;
};
struct LogHeader {
    uint32_t magic, sequence, crc;
};
template <typename T> uint32_t headerCrc(const T &header) {
    static_assert(offsetof(T, crc) + sizeof(uint32_t) == sizeof(T));
    return Crc32::compute(&header, offsetof(T, crc));
}
// What the entries say beside the blocks they count.
void kinds(uint16_t entry, NorWear::Summary &s) {
    if ((entry & KindMask) == SlowEntry) { if ((entry & MsMask) > s.slowestMs) s.slowestMs = entry & MsMask; }
    else if ((entry & KindMask) == LostEntry) s.lost += entry & MsMask;
    else if (entry == ErrorEntry) ++s.errors;
}
// A log page's check, its last word: a page torn or left half programmed by a cut fails it.
uint16_t check(const uint16_t *entries) {
    return uint16_t(Crc32::compute(entries, NorWear::Entries * sizeof *entries));
}
bool blank(const uint8_t *bytes, size_t size) {
    for (size_t i = 0; i < size; ++i)
        if (bytes[i] != 0xff) return false;
    return true;
}
} // namespace

bool NorWear::open() {
    open_ = false;
    const auto &geometry = nor_.geometry();
    if (geometry.capacity != BlockJournal::ChipBytes || geometry.eraseSize != BlockBytes || geometry.pageSize != PageBytes)
        return false;
    busy_ = true;
    // The copy in force: the newer of the valid ones (its header and its counts' CRC).
    int best = -1;
    CopyHeader header{}, chosen{};
    for (unsigned copy = 0; copy < 2; ++copy) {
        if (!nor_.read(copyAddress(copy), &header, sizeof header)) { busy_ = false; return false; }
        if (header.magic != CopyMagic || header.crc != headerCrc(header)) continue;
        Crc32 crc;
        uint8_t page[PageBytes];
        bool read = true;
        for (uint32_t offset = 0; read && offset < CountBlocks * BlockBytes; offset += PageBytes) {
            read = nor_.read(copyAddress(copy) + BlockBytes + offset, page, sizeof page);
            crc.update(page, sizeof page);
        }
        if (!read) { busy_ = false; return false; }
        if (crc.value() != header.dataCrc) continue;
        if (best < 0 || int32_t(header.sequence - chosen.sequence) > 0) { best = int(copy); chosen = header; }
    }
    if (best < 0) {
        // An empty room: copy 0 with no erases (its counts erased: stored inverted, they read 0).
        Crc32 crc;
        uint8_t page[PageBytes];
        std::memset(page, 0xff, sizeof page);
        for (uint32_t offset = 0; offset < CountBlocks * BlockBytes; offset += PageBytes) crc.update(page, sizeof page);
        chosen = {CopyMagic, 1, crc.value(), 0, 0, 0, 0, 0, 0, 0};
        chosen.crc = headerCrc(chosen);
        for (uint32_t block = 0; block < CopyBlocks; ++block)
            if (!nor_.eraseSector(copyAddress(0) + block * BlockBytes)) { busy_ = false; return false; }
        if (!nor_.programPage(copyAddress(0), reinterpret_cast<const uint8_t *>(&chosen), sizeof chosen)) {
            busy_ = false;
            return false;
        }
        best = 0;
    }
    copy_ = unsigned(best);
    sequence_ = chosen.sequence;
    errors_ = chosen.errors;
    slowestMs_ = chosen.slowestMs;
    savedLost_ = chosen.lost;
    // The log of this copy: its blocks in order, the last one written on past its last page not blank (a
    // page that failed stays blank among written ones: tally() skips it).
    logBlock_ = 0;
    page_ = Pages;
    for (uint32_t block = 0; block < LogBlocks; ++block) {
        LogHeader log;
        if (!nor_.read(logAddress(block), &log, sizeof log)) { busy_ = false; return false; }
        if (log.magic != LogMagic || log.crc != headerCrc(log) || log.sequence != sequence_) break;
        logBlock_ = block + 1;
        page_ = 1;
        uint8_t page[PageBytes];
        for (uint32_t index = 1; index < Pages; ++index) {
            if (!nor_.read(logAddress(block) + index * PageBytes, page, sizeof page)) { busy_ = false; return false; }
            if (!blank(page, sizeof page)) page_ = index + 1;
        }
    }
    busy_ = false;
    open_ = true;
    return true;
}

void NorWear::add(uint16_t entry) {
    if (used_ == Entries && (!open_ || !flush())) {
        ++lost_;
        return;
    }
    buffer_[used_++] = entry;
}
void NorWear::erased(uint32_t address, uint32_t ms, bool ok) {
    if (busy_) return; // The counter's own erases.
    if (address / BlockBytes < Blocks) add(uint16_t(address / BlockBytes));
    if (ok && ms >= SlowMs) add(uint16_t(SlowEntry | (ms < MsMask ? ms : MsMask)));
}
void NorWear::failed() {
    if (!busy_) add(ErrorEntry);
}

bool NorWear::prepareLog() {
    if (logBlock_ == LogBlocks) return false; // Full: fold() makes room.
    const uint32_t address = logAddress(logBlock_);
    LogHeader log{LogMagic, sequence_, 0};
    log.crc = headerCrc(log);
    if (!nor_.eraseSector(address) || !nor_.programPage(address, reinterpret_cast<const uint8_t *>(&log), sizeof log))
        return false;
    ++logBlock_;
    page_ = 1;
    return true;
}
bool NorWear::flush() {
    if (!open_ || (!used_ && !lost_)) return true;
    busy_ = true;
    if ((!logBlock_ || page_ == Pages) && !prepareLog()) { busy_ = false; return false; }
    // What was dropped since, if there is room: kept across a restart before the next fold.
    uint32_t noted = 0;
    if (lost_ && used_ < Entries) {
        noted = lost_ < MsMask ? lost_ : MsMask;
        buffer_[used_++] = uint16_t(LostEntry | noted);
    }
    for (uint32_t i = used_; i < Entries; ++i) buffer_[i] = Empty;
    buffer_[Entries] = check(buffer_);
    // The page is written once, whatever it holds: a cut leaves it whole, torn or blank, never added to.
    const bool written = nor_.programPage(logAddress(logBlock_ - 1) + page_ * PageBytes,
                                          reinterpret_cast<const uint8_t *>(buffer_), PageBytes);
    ++page_;
    if (written) lost_ -= noted;
    else lost_ += used_ - (noted ? 1 : 0); // Its erases: dropped now (the dropped count stays as it was).
    used_ = 0;
    busy_ = false;
    // A full page had no room for the dropped count: a page of its own (rare: only after drops).
    return written && lost_ && !noted ? flush() : written;
}
// Not again after a fold failed (a worn copy block): five erases and a stall on every idle pass else.
bool NorWear::due() const { return open_ && !foldFailed_ && logBlock_ * 4 >= LogBlocks * 3; }

// The log's entries (and `withBuffer`, those in RAM) added to `counts`, the blocks first..first+PerBlock-1;
// `s` takes the other entries when `others`.
bool NorWear::tally(uint32_t first, uint32_t *counts, bool withBuffer, bool others, Summary &s) {
    const auto take = [&](uint16_t entry) {
        if (entry == Empty) return;
        if (entry < Blocks) {
            if (entry >= first && entry - first < PerBlock) ++counts[entry - first];
        } else if (others) kinds(entry, s);
    };
    uint16_t page[Entries + 1];
    for (uint32_t block = 0; block < logBlock_; ++block) {
        const uint32_t pages = block + 1 == logBlock_ ? page_ : Pages;
        for (uint32_t index = 1; index < pages; ++index) {
            if (!nor_.read(logAddress(block) + index * PageBytes, page, sizeof page)) return false;
            if (page[Entries] != check(page)) continue; // Blank, torn or failed: none of it counts.
            for (uint32_t i = 0; i < Entries; ++i) take(page[i]);
        }
    }
    if (withBuffer)
        for (uint32_t i = 0; i < used_; ++i) take(buffer_[i]);
    return true;
}

// The counts of the copy in force plus the log (and RAM), a block of counts at a time in scratch;
// `target` (a copy index; 2: none) takes them, a new copy.
bool NorWear::count(uint8_t *scratch, unsigned target, bool withBuffer, Summary &s, uint32_t &dataCrc) {
    s = {};
    s.errors = errors_;
    s.slowestMs = slowestMs_;
    s.lost = savedLost_ + lost_;
    Crc32 crc;
    auto *counts = reinterpret_cast<uint32_t *>(scratch);
    for (uint32_t block = 0; block < CountBlocks; ++block) {
        if (!nor_.read(copyAddress(copy_) + (1 + block) * BlockBytes, scratch, BlockBytes)) return false;
        for (uint32_t i = 0; i < PerBlock; ++i) counts[i] = ~counts[i];
        if (!tally(block * PerBlock, counts, withBuffer, block == 0, s)) return false;
        for (uint32_t i = 0; i < PerBlock; ++i) {
            s.total += counts[i];
            if (counts[i] > s.maxErases) { s.maxErases = counts[i]; s.block = block * PerBlock + i; }
            counts[i] = ~counts[i];
        }
        if (target < 2) {
            const uint32_t address = copyAddress(target) + (1 + block) * BlockBytes;
            for (uint32_t offset = 0; offset < BlockBytes; offset += PageBytes) {
                bool erased = true; // A page of no erases stays as the erase left it.
                for (uint32_t i = 0; i < PageBytes; ++i) erased = erased && scratch[offset + i] == 0xff;
                if (!erased && !nor_.programPage(address + offset, scratch + offset, PageBytes)) return false;
            }
        }
        crc.update(scratch, BlockBytes);
        Watchdog::progress();
    }
    dataCrc = crc.value();
    return true;
}

bool NorWear::fold(uint8_t *scratch) {
    if (!open_) return false;
    busy_ = true;
    const unsigned next = 1 - copy_;
    Summary s;
    uint32_t dataCrc = 0;
    bool done = true;
    for (uint32_t block = 0; done && block < CopyBlocks; ++block) done = nor_.eraseSector(copyAddress(next) + block * BlockBytes);
    done = done && count(scratch, next, false, s, dataCrc);
    // Its header last: until then the copy in force and its log stand.
    CopyHeader header{CopyMagic, sequence_ + 1, dataCrc, s.total, s.maxErases, s.block, s.errors, s.slowestMs, s.lost, 0};
    header.crc = headerCrc(header);
    done = done && nor_.programPage(copyAddress(next), reinterpret_cast<const uint8_t *>(&header), sizeof header);
    if (done) {
        copy_ = next;
        sequence_ = header.sequence;
        errors_ = s.errors;
        slowestMs_ = s.slowestMs;
        savedLost_ = s.lost;
        lost_ = 0;
        logBlock_ = 0; // The log extended the old copy: its blocks no longer count.
        page_ = Pages;
    }
    foldFailed_ = !done; // The next start tries again.
    busy_ = false;
    return done;
}

bool NorWear::summary(uint8_t *scratch, Summary &out) {
    if (!open_) return false;
    busy_ = true;
    uint32_t dataCrc;
    const bool done = count(scratch, 2, true, out, dataCrc);
    busy_ = false;
    return done;
}
} // namespace openosc
