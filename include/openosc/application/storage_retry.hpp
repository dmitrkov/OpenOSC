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
    void failed(uint32_t now) { pending_ = true; triedAt_ = now; }
    bool due(uint32_t now) const { return pending_ && now - triedAt_ >= IntervalMs; } // Across the counter's wrap.
    void tried(uint32_t now) { triedAt_ = now; }
    void recovered() { pending_ = false; }

private:
    bool pending_ = false;
    uint32_t triedAt_ = 0;
};
} // namespace openosc
