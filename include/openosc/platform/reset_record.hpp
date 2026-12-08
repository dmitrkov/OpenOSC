#pragma once
#include <cstdint>

namespace openosc {
// Why the previous run of our firmware ended, written just before it reset (docs/WATCHDOG.md).
// It lies in DTCM above both images' RAM (0x2001FF00) and below RecoveryRequest (0x2001FFC0): our
// images never place data there and the factory boot's stack starts at 0x2001EEF0. On a ZT703S the factory
// boot leaves it intact across a reset (SYSTem:RESet:TEST, fork #41); a ZT706S was not checked. The record
// is used only when it validates.
struct ResetRecord {
    // StackOverflow: the application stack reached its guard above .bss (StackGuard). Assert: a failed LVGL
    // assertion (pc: its caller; detail: the LVGL heap's free bytes << 16 | its largest free block).
    // Stall: pc is the code that serviced the wait, or with lr set the code the ms tick interrupted.
    enum class Cause : uint32_t { None, Fault, Interrupt, InitFailure, Stall, StackOverflow, Assert };
    enum class Source : uint32_t { Recovery = 1, Application = 2 };
    static constexpr uint32_t Address = 0x2001ff80, Magic = 0x57444f47; // "WDOG"
    uint32_t magic, cause, source, pc, lr, excReturn, cfsr, hfsr, detail, check;

    // Inline only: the fault handler seals a record without calling anything.
    __attribute__((always_inline)) static inline uint32_t checksum(const volatile ResetRecord &r) {
        return ~(r.magic + r.cause * 3 + r.source * 5 + r.pc * 7 + r.lr * 11 + r.excReturn * 13 +
                 r.cfsr * 17 + r.hfsr * 19 + r.detail * 23);
    }
    __attribute__((always_inline)) static inline void seal(volatile ResetRecord &r) {
        r.magic = Magic;
        r.check = checksum(r);
    }
    static bool valid(const volatile ResetRecord &r) {
        return r.magic == Magic && r.check == checksum(r) && r.cause >= uint32_t(Cause::Fault) &&
               r.cause <= uint32_t(Cause::Assert);
    }
    // Recovery's start (PR #29): Recovery itself faulted last time (a fault or an unexpected interrupt,
    // e.g. on an ECC-broken header after a cut update), so its menu comes up instead of an auto-start into
    // the same fault. Taken once: the record is consumed, the next start launches as before. A malloc of
    // Recovery's counts too (fork #61): its record is an InitFailure with the detail `heapFailure`
    // (Watchdog::HeapFailure), and on the way to the application it would end every start alike. That
    // record is not consumed: Recovery shows no cause, so the application reports it at its next start (the
    // menu's START) and consumes it there, and every start before that brings the menu.
    static bool takeRecoveryFault(volatile ResetRecord &r, uint32_t heapFailure) {
        if (!valid(r) || r.source != uint32_t(Source::Recovery)) return false;
        if (r.cause == uint32_t(Cause::InitFailure) && r.detail == heapFailure) return true;
        const bool faulted = r.cause == uint32_t(Cause::Fault) || r.cause == uint32_t(Cause::Interrupt);
        if (faulted) r.magic = 0;
        return faulted;
    }
    // A requested end of `source`'s run (a power off, a restart, a start of the other image) is no failure: a
    // Stall it recorded while a slow step went on (a NOR wait past WatchdogPolicy::StallMs that then
    // succeeded) is taken back, as the main loop's next pass would have (fork #41). Nothing else is: the
    // application's failure that Recovery carries to the application's next start stays.
    static void forgetStall(volatile ResetRecord &r, Source source) {
        if (valid(r) && r.cause == uint32_t(Cause::Stall) && r.source == uint32_t(source)) r.magic = 0;
    }
    // `source`'s sealed Assert record: a fault that follows while the failed assertion's heap is read does not
    // replace it (fork #42). Inline only, as the fault handler needs it.
    __attribute__((always_inline)) static inline bool asserted(const volatile ResetRecord &r, Source source) {
        return r.magic == Magic && r.check == checksum(r) && r.cause == uint32_t(Cause::Assert) && r.source == uint32_t(source);
    }
    // The other image's valid record: a Stall of `source`'s is not written over it (fork #41).
    static bool another(const volatile ResetRecord &r, Source source) { return valid(r) && r.source != uint32_t(source); }
    // A valid record that a Stall of `source`'s is not written over: a stall may still be taken back, so it
    // replaces only an older stall of its own image. The other image's record stays (fork #41), and so does a
    // failure of `source`'s own that is still to be reported: Recovery keeps its malloc and its failed start
    // for the application's next start (fork #61).
    static bool outlastsStall(const volatile ResetRecord &r, Source source) {
        return valid(r) && (r.source != uint32_t(source) || r.cause != uint32_t(Cause::Stall));
    }
#if defined(__arm__) || defined(__thumb__)
    static volatile ResetRecord &retained() { return *reinterpret_cast<volatile ResetRecord *>(Address); }
#else
    static volatile ResetRecord &retained(); // Host tests provide the storage.
#endif
};
// Where the application's main loop was (fork #42), in the word after the record: written at every stage of
// a pass, so a reset that could record nothing (a loop that serviced nothing with interrupts masked, a core
// lockup) still tells the stage it came in. Start: before the first pass. Only a marked word counts: the RAM is
// random after a power-on. Recovery leaves the word alone.
struct RunStage {
    enum Stage : uint32_t { None, Start, Data, Remote, Service, Files, Display, Input, Shot, Decode, Store, Render, Count };
    static constexpr uint32_t Address = ResetRecord::Address + sizeof(ResetRecord), Mark = 0x53540000; // "ST"
    static constexpr uint32_t word(Stage stage) { return Mark | stage; }
    static uint32_t stage(uint32_t word) {
        return (word & 0xffff0000u) == Mark && (word & 0xffffu) < Count ? word & 0xffffu : uint32_t(None);
    }
#if defined(__arm__) || defined(__thumb__)
    static volatile uint32_t &retained() { return *reinterpret_cast<volatile uint32_t *>(Address); }
    __attribute__((always_inline)) static inline void at(Stage stage) { retained() = word(stage); }
    // A requested end of the run: what resets next (Recovery, the factory boot) is not this loop's stage.
    static void clear() { retained() = 0; }
#endif
};
static_assert(sizeof(ResetRecord) + sizeof(uint32_t) <= 0x40, "ResetRecord and RunStage must end below RecoveryRequest (0x2001FFC0)");

// A stacked exception frame is read only when all of its eight words lie in DTCM, word aligned.
struct ExceptionFrame {
    static constexpr uintptr_t Begin = 0x20000000, End = 0x20020000;
    __attribute__((always_inline)) static inline bool readable(uintptr_t frame) {
        return !(frame & 3) && frame >= Begin && frame <= End - 32;
    }
};
} // namespace openosc
