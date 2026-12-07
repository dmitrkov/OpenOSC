#pragma once
#include "openosc/companion/protocol.hpp"
#include "openosc/i18n/text_id.hpp"
#include <cstdint>

namespace openosc::companion {
// When the instrument wakes the sleeping Wireless Module, and when it puts a module it woke back to sleep.
// A module the user left on (bve#443, fork #52) is woken at the start as the user's: not quiet, and it stays
// on until its own idle sleep. While it is left on and asleep, it is woken to send files (fork #29, developer
// 2026-12-06): after a file the module sends is written while sending is on (the upload state it reported
// awake, kept in RAM only), and every RetryMs while files wait; never below the battery threshold (#22).
// A module woken for files sleeps again once nothing is left to send, when no network comes for NoNetworkMs,
// or when it turns out not to send files. One the user woke, or touched since, is not put to sleep. Quiet:
// the menu shows no "Waking" notice. A module the user turned off is never woken (fork #47).
// From any module that is on and has the time, the user's too, the instrument takes it while it has none
// (bve#443, fork #55).
class UploadWake {
public:
    // MaxQuietMs: files that cannot go (a server failing again and again) do not keep it awake for long;
    // MaxTransferMs while it is still reading a file. RetryMs doubles up to MaxRetryMs while wakes find no
    // network (the field, an access point). ScanWaitMs: a file written while it is awake, until it has looked.
    static constexpr uint32_t RetryMs = 15 * 60 * 1000, MaxRetryMs = 4 * 60 * 60 * 1000, NoNetworkMs = 60000,
                              UnknownMs = 10000, MaxQuietMs = 10 * 60 * 1000, MaxTransferMs = 60 * 60 * 1000,
                              ScanWaitMs = 75000;
    // The battery's verdict takes three windows of 2 s at most (BatteryGauge::LowWindows) from the main loop's
    // first pass, where this is first polled too; a gauge that gives none does not hold the start past this.
    static constexpr uint32_t SettleMs = 10000;
    // Asleep: off, or no reply (without a state saying sending is on, it is not woken again for files).
    enum class Phase : uint8_t { Asleep, Waking, Awake, Other }; // Other: stopping, Wireless SWD.
    // Clock: ask the module for the time (#11). Hint: tell that files wait for a module that is off (#47).
    enum class Action : uint8_t { None, Wake, Sleep, Clock, Hint };
    static constexpr uint32_t HintDelayMs = 3500; // Past the 3 s the notice of the file's own save shows.
    struct Input {
        uint32_t now;
        Phase phase;
        UploadState state; // The module's status now (Unknown while asleep: Link forgets it).
        uint32_t published; // storage::publishedCount(): the files the module sends written so far.
        bool address;       // The module has an address in Station mode (an access point has no internet).
        bool low;           // The battery is below the module's threshold (#22).
        bool clockNeeded;   // The instrument has no time yet: taken from a module that is on and has it (#11).
        bool timeValid;     // The module has the time (Flag::TimeValid).
        bool inUse;         // Someone on the module: an SCPI session, a client of its access point.
        bool transferring;  // The module reads the instrument's files (Flag::FileRequest).
        bool left;          // The user left the module on (Preferences::companionPower, bve#443).
        bool settling;      // `low` is not a verdict yet (BatteryGauge::companionSettled): the first seconds.
        bool sends;         // It sent files when it last reported (Preferences::companionUpload).
    };
    Action poll(const Input &in) {
        // The link forgets the status when the module sleeps: the last state it reported awake stands.
        if (in.phase == Phase::Awake && in.state != UploadState::Unknown) known_ = in.state;
        leftOn_ = in.phase == Phase::Awake && !quiet_;
        if (!started_) { // The instrument's start, once the battery's verdict is in.
            if (!polled_) { polled_ = true; firstAt_ = in.now; seen_ = in.published; } // A file written while it waits counts.
            if (in.settling && uint32_t(in.now - firstAt_) < SettleMs) return Action::None;
            started_ = true;
            if (in.phase != Phase::Asleep || in.low || !in.left) return Action::None;
            wokenAt_ = in.now; // Left on (fork #52): woken as the user's, so never put back to sleep here.
            return Action::Wake;
        }
        if (in.phase != Phase::Asleep || in.left) hintPending_ = false; // Woken, or left on again: it finds the file.
        switch (in.phase) {
        case Phase::Asleep: {
            quiet_ = false;
            clockAsks_ = 0; // On again, it is asked for the time anew.
            const bool written = in.published != seen_;
            seen_ = in.published;
            if (!in.left) { // Turned off by the user: never woken (fork #47). That its files wait is told once.
                // Written now; or before it was turned off and not yet seen by it, or waiting at its last
                // report. Not below the battery threshold: the Power row the hint points to would refuse.
                const bool waiting = written || (writtenAwake_ && uint32_t(in.now - writtenAt_) < ScanWaitMs) ||
                                     known_ == UploadState::Pending;
                writtenAwake_ = false;
                if (waiting && !in.low && !hinted_ && !hintPending_ && sends(in.sends)) { hintPending_ = true; hintAt_ = in.now; }
                if (!hintPending_ || uint32_t(in.now - hintAt_) < HintDelayMs) return Action::None;
                hintPending_ = false;
                hinted_ = true;
                return Action::Hint;
            }
            if (in.low) return Action::None;
            if (written && sends(in.sends)) { // What it reported in this run, else at its last report before.
                retryMs_ = RetryMs; // A new file: a network may be there again.
                return wake(in.now);
            }
            if (known_ == UploadState::Pending && uint32_t(in.now - wokenAt_) >= retryMs_) return wake(in.now);
            return Action::None;
        }
        case Phase::Awake: {
            if (in.published != seen_) { // The module finds it at its next look at the folders.
                seen_ = in.published;
                writtenAwake_ = true;
                writtenAt_ = in.now;
            }
            if (in.state == UploadState::Pending) writtenAwake_ = false;
            if (in.inUse) quiet_ = false;
            // The time of any module that is on and has it (bve#443): asked until clockSent(), and again
            // every ClockRetryMs while the instrument still has none; at once the next time the module has it.
            // ClockAsks requests while it stays on: each counts as use on the module (its idle sleep starts
            // again), and one that expires restarts the link (LinkRecovery).
            const bool clock = in.clockNeeded && in.timeValid;
            if (!clock) clockAsked_ = false;
            const bool askClock = clock && clockAsks_ < ClockAsks &&
                                  (!clockAsked_ || uint32_t(in.now - clockAskedAt_) >= ClockRetryMs);
            if (!quiet_) { // The user's: files that wait are tried RetryMs after it was last on.
                wokenAt_ = in.now;
                return askClock ? Action::Clock : Action::None;
            }
            if (!awakeSeen_) { awakeSeen_ = true; awakeSince_ = in.now; }
            const uint32_t awake = in.now - awakeSince_;
            const bool overdue = awake >= (in.transferring ? MaxTransferMs : MaxQuietMs);
            if (askClock && !overdue) return Action::Clock; // A link that never takes it does not keep the wake.
            // A Station with an address gets the time from the internet within seconds; an access point not.
            const bool clockWait = in.clockNeeded && in.address && awake < NoNetworkMs;
            const bool scanWait = writtenAwake_ && uint32_t(in.now - writtenAt_) < ScanWaitMs;
            const bool noNetwork = in.state == UploadState::Pending && !in.address && awake >= NoNetworkMs;
            const bool done = (!clockWait && !scanWait &&
                               (in.state == UploadState::Off || in.state == UploadState::Empty ||
                                (in.state == UploadState::Unknown && awake >= UnknownMs) || noNetwork)) ||
                              overdue;
            if (!done) return Action::None;
            quiet_ = writtenAwake_ = false;
            retryMs_ = noNetwork ? (retryMs_ >= MaxRetryMs / 2 ? MaxRetryMs : retryMs_ * 2) : RetryMs;
            return Action::Sleep;
        }
        default: return Action::None;
        }
    }
    static constexpr uint32_t ClockRetryMs = 5000; // As upstream (bve#443).
    static constexpr unsigned ClockAsks = 3;
    void clockSent(uint32_t now) { // The link took the Clock request.
        clockAsked_ = true;
        clockAskedAt_ = now;
        ++clockAsks_;
    }
    // A key on the module's menu or power: the user's module from now on.
    void user() {
        quiet_ = false;
        retryMs_ = RetryMs;
    }
    bool quiet() const { return quiet_; }
    // The user's module has answered: its power is remembered as on (Preferences::companionPower, bve#443).
    // Not at the wake itself, which a module that is not fitted or is updating never answers.
    bool leftOn() const { return leftOn_; }
    // What the settings keep as "the module sends files" (Preferences::companionUpload): its last report in
    // this run; `before`, what they kept, until it reports.
    bool sends(bool before) const { return known_ == UploadState::Unknown ? before : uploadEnabled(known_); }

private:
    Action wake(uint32_t now) {
        quiet_ = true;
        wokenAt_ = now;
        awakeSeen_ = clockAsked_ = false;
        return Action::Wake;
    }
    bool started_ = false, quiet_ = false, awakeSeen_ = false, clockAsked_ = false, writtenAwake_ = false;
    bool polled_ = false, leftOn_ = false, hintPending_ = false, hinted_ = false;
    UploadState known_ = UploadState::Unknown;
    uint8_t clockAsks_ = 0;
    uint32_t seen_ = 0, wokenAt_ = 0, awakeSince_ = 0, writtenAt_ = 0, retryMs_ = RetryMs, firstAt_ = 0, hintAt_ = 0;
    uint32_t clockAskedAt_ = 0;
};
// The Wireless Module menu's "Send files" row (developer 2026-12-07): what the module does with new files
// once it has reported (Link::Status::reported), and that the module is off while it is: the row is where a
// user looks when files stop arriving.
constexpr i18n::TextId uploadRow(bool off, bool reported, UploadState state) {
    using T = i18n::TextId;
    if (off) return T::CompanionUploadModuleOff;
    if (!reported) return T::Count; // Waking, no reply, Wireless SWD, or on before its first Status: nothing yet.
    return state == UploadState::Pending ? T::CompanionUploadPending : state == UploadState::Empty ? T::On
         : state == UploadState::Off ? T::Off : T::CompanionUpdateEsp; // Unknown: an older module.
}
} // namespace openosc::companion
