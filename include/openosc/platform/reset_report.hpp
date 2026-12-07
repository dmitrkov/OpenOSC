#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include "openosc/platform/diagnostics.hpp"
#include "openosc/platform/reset_record.hpp"

namespace openosc {
// How the previous run ended, as the instrument tells it (fork #41): the reset flags (RCC_RSR at this start:
// of every reset since the application last started, which clears them) and the ResetRecord the previous run
// left, both kept in boot_diagnostics by ResetDiagnostics::capture. Pure text and rules: SYSTem:RESet?, the
// About page's line and the notice at the start read the same.
// A record that is absent proves nothing by itself: whether the factory boot keeps the record and the flags
// across a reset is established on an instrument with SYSTem:RESet:TEST, not here.
struct ResetReport {
    // The longest SYSTem:RESet? answer and brief text, with their terminators.
    static constexpr size_t TextBytes = 112, BriefBytes = 24;
    // RCC_RSR's reset flags (vendor/cmsis/stm32h7b0xx.h, RCC_RSR_*RSTF_Pos).
    static constexpr uint32_t Brownout = 1u << 21, Pin = 1u << 22, PowerOn = 1u << 23, Software = 1u << 24,
                              Watchdog = 1u << 26, Window = 1u << 28;
    uint32_t flags, cause, source, pc, lr, cfsr, hfsr, detail, watchdog; // cause 0: no valid record.
    uint32_t stage; // RunStage of the previous run, 0: unknown.

    static ResetReport of(const volatile Diagnostics &d) {
        return {d.resetFlags, d.lastCause, d.lastSource, d.lastPc, d.lastLr, d.lastCfsr, d.lastHfsr, d.lastDetail, d.watchdog,
                d.lastStage};
    }
    // flags,cause,source,pc,lr,cfsr,hfsr,detail,watchdog,stage (watchdog: this run's Watchdog::Status; stage: the
    // previous run's RunStage, appended in fork #42). All of it or
    // nothing: 0 and an empty text when it does not fit.
    size_t text(char *out, size_t size) const {
        const int count = std::snprintf(out, size, "0x%08lX,%lu,%lu,0x%08lX,0x%08lX,0x%08lX,0x%08lX,0x%08lX,%lu,%lu", wide(flags),
                                        wide(cause), wide(source), wide(pc), wide(lr), wide(cfsr), wide(hfsr), wide(detail), wide(watchdog),
                                        wide(stage));
        if (count > 0 && size_t(count) < size) return size_t(count);
        if (size) *out = 0;
        return 0;
    }
    // A record (a fault, an unexpected interrupt, a stall, a broken stack guard, a failed start) or a watchdog
    // reset without one. A power-on and a requested restart (software reset, no record) are not; nor is a
    // stall of Recovery's with no watchdog reset: it went on and started the application in that pass (a
    // Recovery from before ResetRecord::forgetStall leaves that record).
    bool unexpected() const {
        if (flags & (Watchdog | Window)) return true;
        return cause != 0 && !(cause == uint32_t(ResetRecord::Cause::Stall) && source == uint32_t(ResetRecord::Source::Recovery));
    }
    // "IWDG stack 12", "SOFT fault 0804A1B2", "POWER", "none": the reset, then the record's cause with its one
    // telling number (a fault's or a stall's address, the vector, the start's error, the guard words left). Cut
    // to the buffer; the length written.
    size_t brief(char *out, size_t size) const {
        const char *reset = flags & Window ? "WWDG" : flags & Watchdog ? "IWDG" : flags & Software ? "SOFT"
                          : flags & (PowerOn | Brownout) ? "POWER" : flags & Pin ? "PIN" : "";
        char why[20] = "";
        switch (ResetRecord::Cause(cause)) {
        case ResetRecord::Cause::Fault: std::snprintf(why, sizeof why, "fault %08lX", wide(pc)); break;
        case ResetRecord::Cause::Interrupt: std::snprintf(why, sizeof why, "irq %lu", wide(detail)); break;
        case ResetRecord::Cause::InitFailure: std::snprintf(why, sizeof why, "init %08lX", wide(detail)); break;
        case ResetRecord::Cause::Stall: std::snprintf(why, sizeof why, "stall %08lX", wide(pc)); break;
        case ResetRecord::Cause::StackOverflow: std::snprintf(why, sizeof why, "stack %lu", wide(detail)); break;
        case ResetRecord::Cause::Assert: std::snprintf(why, sizeof why, "assert %08lX", wide(pc)); break;
        default: break;
        }
        // A watchdog reset that recorded nothing: where the main loop was, when that is known.
        static constexpr const char *const Stages[RunStage::Count] = {"", "start", "data", "remote", "service", "files", "display",
                                                                      "input", "shot", "decode", "store", "render"};
        if (!*why && (flags & (Watchdog | Window)) && stage > RunStage::None && stage < RunStage::Count)
            std::snprintf(why, sizeof why, "at %s", Stages[stage]);
        const int count = std::snprintf(out, size, "%s%s%s", reset, *reset && *why ? " " : "", *why || *reset ? why : "none");
        return count <= 0 || !size ? 0 : size_t(count) < size ? size_t(count) : size - 1;
    }

private:
    static unsigned long wide(uint32_t value) { return value; }
};
} // namespace openosc
