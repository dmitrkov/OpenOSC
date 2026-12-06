#pragma once
#include <cstdint>

namespace openosc {
// When the running device writes its waiting settings and theme (ApplicationController::store, fork #18):
// QuietMs after the last change, but LatestMs after the first at the latest (changes that keep coming
// are not held back for ever), and at once when Settings closes. Fewer saves while one adjusts
// (fork #26, NOR wear: each is ~5 journaled writes, 4 of them the folder's block) for at most LatestMs
// of changes a reset or a flat battery may lose. After a failed save (a full or unreadable volume):
// RetryMs on, not an erase every minute, unless Settings closes.
class SaveTiming {
public:
    static constexpr uint32_t QuietMs = 120000, LatestMs = 300000, RetryMs = 600000;
    bool waiting() const { return waiting_; }
    void changed(uint32_t now) {
        last_ = now;
        if (waiting_) return;
        waiting_ = true;
        first_ = now;
    }
    void closed() {
        if (!waiting_) return;
        due_ = true;
        retrying_ = false;
    }
    void clear() { waiting_ = due_ = retrying_ = false; }
    bool due(uint32_t now) const {
        if (!waiting_) return false;
        if (retrying_) return since(now, failedAt_) >= RetryMs;
        return due_ || since(now, last_) >= QuietMs || since(now, first_) >= LatestMs;
    }
    void saved(bool ok, uint32_t now) {
        if (ok) { clear(); return; }
        retrying_ = true;
        due_ = false;
        failedAt_ = now;
    }

private:
    // Elapsed time across the counter's wrap, for waits up to ~49 days; a stamp up to AheadMs after `now`
    // (a handler that read the clock after the pass did) has not elapsed at all.
    static constexpr uint32_t AheadMs = 3600000;
    static uint32_t since(uint32_t now, uint32_t stamp) {
        const uint32_t elapsed = now - stamp;
        return elapsed > 0u - AheadMs ? 0 : elapsed;
    }
    bool waiting_ = false, due_ = false, retrying_ = false;
    uint32_t first_ = 0, last_ = 0, failedAt_ = 0;
};
} // namespace openosc
