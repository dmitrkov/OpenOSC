#pragma once
#include <cstdint>

namespace openosc {
// The storage that failed at start before the mount (the NOR or its journal: no volume, no settings read;
// fork #23), tried again once a minute while the device runs. Once it answers, no more tries: a restart
// then mounts it with the start's whole check (fork #15), which the running device cannot do (its memory
// is the capture's by then).
class StorageRetry {
public:
    static constexpr uint32_t IntervalMs = 60000;
    // A journal that fails may have erased and programmed on the way (a replay of a cut write): it runs
    // this many times at most, the start's included. A NOR that does not answer writes nothing.
    static constexpr uint8_t JournalTries = 3;
    // No volume at start; `norStarted`: the NOR's start finished (its journal failed), else the NOR's own.
    void failed(uint32_t now, bool norStarted) {
        state_ = State::Waiting; triedAt_ = now; norStarted_ = norStarted; journalFailures_ = norStarted;
    }
    bool due(uint32_t now) const { return state_ == State::Waiting && now - triedAt_ >= IntervalMs; } // Across the wrap.
    void tried(uint32_t now) { triedAt_ = now; }
    // Only a finished start: one that fails part-way can have set the chip's size already.
    bool norStarted() const { return norStarted_; }
    void norAnswered() { norStarted_ = true; }
    void journalFailed() { if (++journalFailures_ >= JournalTries) state_ = State::Off; }
    void recovered() { state_ = State::Back; }
    bool back() const { return state_ == State::Back; } // A restart would mount it.
    // The restart notice: due until shown (the UI up, no other notice on screen), then once only.
    bool noticeDue() const { return state_ == State::Back && !noticed_; }
    void noticed() { noticed_ = true; }

private:
    enum class State : uint8_t { Off, Waiting, Back };
    State state_ = State::Off;
    bool norStarted_ = false, noticed_ = false;
    uint8_t journalFailures_ = 0;
    uint32_t triedAt_ = 0;
};

class NorFlash;
class BlockDevice;
// One try when `retry` is due, else nothing: the NOR's start unless it finished, then the disk's (its
// journal may finish a cut write, as at a start). The volume is not mounted.
void retryStorageStart(StorageRetry& retry, NorFlash& nor, BlockDevice& disk, uint32_t now);
} // namespace openosc
