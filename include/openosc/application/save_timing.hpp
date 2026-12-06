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
        if (retrying_) return int32_t(now - retryAt_) >= 0;
        return due_ || int32_t(now - last_) >= int32_t(QuietMs) || int32_t(now - first_) >= int32_t(LatestMs);
    }
    void saved(bool ok, uint32_t now) {
        if (ok) { clear(); return; }
        retrying_ = true;
        due_ = false;
        retryAt_ = now + RetryMs;
    }

private:
    bool waiting_ = false, due_ = false, retrying_ = false;
    uint32_t first_ = 0, last_ = 0, retryAt_ = 0;
};
} // namespace openosc
