#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>

namespace openosc::companion {
// When the instrument wakes the sleeping Wireless Module to send files, and when it puts a module it woke
// back to sleep (fork #29, developer 2026-12-06). It wakes it once at the start (which also brings the
// upload state, kept in RAM only), after a file the module sends is written while sending is on, and every
// RetryMs while files wait; never below the battery threshold (#22). A module it woke sleeps again once
// nothing is left to send, when no network comes for NoNetworkMs, or when it turns out not to send files.
// A module the user woke, or touched since, is left alone. Quiet: the menu shows no "Waking" notice.
class UploadWake {
public:
    // MaxQuietMs: files that cannot go (a server failing again and again) do not keep it awake for long.
    static constexpr uint32_t RetryMs = 15 * 60 * 1000, NoNetworkMs = 60000, UnknownMs = 10000, MaxQuietMs = 10 * 60 * 1000;
    // Asleep: off, or no reply (without a state saying sending is on, it is not woken again for files).
    enum class Phase : uint8_t { Asleep, Waking, Awake, Other }; // Other: stopping, Wireless SWD.
    enum class Action : uint8_t { None, Wake, Sleep, Clock }; // Clock: ask the module for the time (#11).
    struct Input {
        uint32_t now;
        Phase phase;
        UploadState state; // The module's status now (Unknown while asleep: Link forgets it).
        uint32_t published; // storage::publishedCount(): the files the module sends written so far.
        bool address;       // The module has an address in Station mode (an access point has no internet).
        bool low;           // The battery is below the module's threshold (#22).
        bool clockNeeded;   // The instrument has no time yet (developer 2026-12-06: set it at the start wake).
        bool timeValid;     // The module has the time (Flag::TimeValid).
        bool inUse;         // Someone on the module: an SCPI session, a client of its access point.
    };
    Action poll(const Input &in) {
        // The link forgets the status when the module sleeps: the last state it reported awake stands.
        if (in.phase == Phase::Awake && in.state != UploadState::Unknown) known_ = in.state;
        if (!started_) { // The instrument's start.
            started_ = true;
            seen_ = in.published;
            return in.phase == Phase::Asleep && !in.low ? wake(in.now) : Action::None;
        }
        switch (in.phase) {
        case Phase::Asleep: {
            quiet_ = false;
            const bool written = in.published != seen_;
            seen_ = in.published;
            if (in.low) return Action::None;
            if (written && uploadEnabled(known_)) return wake(in.now);
            if (known_ == UploadState::Pending && uint32_t(in.now - wokenAt_) >= RetryMs) return wake(in.now);
            return Action::None;
        }
        case Phase::Awake: {
            seen_ = in.published; // The module looks at the folders itself while it is awake.
            if (in.inUse) quiet_ = false;
            if (!quiet_) return Action::None;
            if (!awakeSeen_) { awakeSeen_ = true; awakeSince_ = in.now; }
            const uint32_t awake = in.now - awakeSince_;
            if (in.clockNeeded && in.timeValid && !clockAsked_) return Action::Clock; // Until clockSent().
            // A Station with an address gets the time from the internet within seconds; an access point not.
            const bool clockWait = in.clockNeeded && in.address && awake < NoNetworkMs;
            const bool done = (!clockWait && (in.state == UploadState::Off || in.state == UploadState::Empty ||
                                              (in.state == UploadState::Unknown && awake >= UnknownMs) ||
                                              (in.state == UploadState::Pending && !in.address && awake >= NoNetworkMs))) ||
                              awake >= MaxQuietMs;
            if (!done) return Action::None;
            quiet_ = false;
            return Action::Sleep;
        }
        default: return Action::None;
        }
    }
    void clockSent() { clockAsked_ = true; } // The link took the Clock request: once per wake.
    void user() { quiet_ = false; } // A key on the module's menu or power: the user's module from now on.
    bool quiet() const { return quiet_; }

private:
    Action wake(uint32_t now) {
        quiet_ = true;
        wokenAt_ = now;
        awakeSeen_ = clockAsked_ = false;
        return Action::Wake;
    }
    bool started_ = false, quiet_ = false, awakeSeen_ = false, clockAsked_ = false;
    UploadState known_ = UploadState::Unknown;
    uint32_t seen_ = 0, wokenAt_ = 0, awakeSince_ = 0;
};
} // namespace openosc::companion
