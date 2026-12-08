#include "openosc/platform/watchdog.hpp"
#include "openosc/platform/diagnostics.hpp"
#include "openosc/platform/reset_record.hpp"
#include "openosc/platform/reset_report.hpp"
#include "openosc/platform/system_reset.hpp"
#include "stm32h7xx.h"

extern "C" uint32_t HAL_GetTick(void);

namespace openosc {
namespace {
#ifdef OPENOSC_APPLICATION
constexpr ResetRecord::Source ThisImage = ResetRecord::Source::Application;
#else
constexpr ResetRecord::Source ThisImage = ResetRecord::Source::Recovery;
#endif
constexpr uint32_t KeyStart = 0xcccc, KeyAccess = 0x5555, KeyRefresh = 0xaaaa;
WatchdogPolicy policy_;
uint32_t status_ = 0, fedAt_ = 0; // fedAt_: the ms tick of the last IWDG reload by service().
StallWatch tickWatch_; // The tick interrupt's own note of a stall; it only reads status_.
uint32_t tickPc_ = 0;  // The code the tick interrupted when it noted the stall.

// Thread mode with interrupts enabled and unmasked by priority: the main loop or a wait inside it,
// never an interrupt.
bool threadContext() { return !__get_IPSR() && !__get_PRIMASK() && !__get_BASEPRI(); }
bool updated() {
    for (uint32_t poll = 0; poll < Watchdog::UpdatePolls; ++poll)
        if (!(IWDG1->SR & (IWDG_SR_PVU | IWDG_SR_RVU | IWDG_SR_WVU))) return true;
    return false;
}
// A window watchdog the factory or a previous image enabled cannot be stopped: refreshed on the same
// policy terms as the IWDG but at every service (its window may be far shorter than a ms), only while
// it would accept the refresh (inside its window).
void refreshWindow() {
    const uint32_t counter = WWDG1->CR;
    if ((counter & WWDG_CR_WDGA) && ((counter & WWDG_CR_T) <= (WWDG1->CFR & WWDG_CFR_W))) WWDG1->CR = WWDG_CR_T | WWDG_CR_WDGA;
}
void record(ResetRecord::Cause cause, uint32_t pc, uint32_t detail, uint32_t lr = 0) {
    auto &r = ResetRecord::retained();
    r.cause = uint32_t(cause); r.source = uint32_t(ThisImage); r.pc = pc; r.lr = lr; r.excReturn = 0;
    r.cfsr = SCB->CFSR; r.hfsr = SCB->HFSR; r.detail = detail;
    ResetRecord::seal(r);
    __DSB();
}
// Feeding stopped: recorded once. Its own frame: service() lies under every wait of the deepest paths.
[[gnu::noinline]] void stalled(uint32_t now, uintptr_t caller) {
    status_ |= Watchdog::Stalled; boot_diagnostics.watchdog = status_;
    // Not over a record that is to be reported: Recovery keeps the application's failure, and its own malloc or
    // failed start, for the application's next start, and a wait of Recovery's that goes on would otherwise
    // replace it and then take it back (fork #41, #61).
    if (ResetRecord::outlastsStall(ResetRecord::retained(), ThisImage)) return;
    // The tick has noted this stall first as a rule (it is what moves `now`): the wait's caller is the record,
    // the code the tick interrupted joins it as lr. Interrupts off: the tick writes the same record.
    __disable_irq();
    record(ResetRecord::Cause::Stall, uint32_t(caller), policy_.sinceProgress(now), tickWatch_.noted() ? tickPc_ : 0);
    __enable_irq();
}
} // namespace

void Watchdog::start() {
    status_ = 0;
    IWDG1->KR = KeyStart;   // Starts IWDG1 and the LSI; a running one (factory boot) is unaffected.
    IWDG1->KR = KeyRefresh; // A full period of the inherited settings for the takeover below.
    IWDG1->KR = KeyAccess;
    IWDG1->PR = PrescalerCode;
    IWDG1->RLR = Reload;
    bool ok = updated();
    IWDG1->WINR = Reload;   // No window; writing WINR also reloads the counter (RM0455 IWDG).
    ok = ok && updated();
    if (!ok) { // Fail closed: an unconfirmed prescaler, reload or window is not a takeover.
        status_ = UpdateTimeout | Halted; boot_diagnostics.watchdog = status_;
        policy_.halt();
        // The previous run's cause is not yet captured: kept, not overwritten.
        if (!ResetRecord::valid(ResetRecord::retained())) record(ResetRecord::Cause::InitFailure, 0, StartFailure);
        SystemReset::now();
    }
    IWDG1->KR = KeyRefresh;
    DBGMCU->APB4FZ1 |= DBGMCU_APB4FZ1_DBG_IWDG1; // Stopped while a debugger halts the core.
    status_ = Configured;
    fedAt_ = HAL_GetTick();
    policy_.begin(fedAt_);
    boot_diagnostics.watchdog = status_;
}
// The IWDG is reloaded only when the ms tick moved since its last reload: a tick that stopped (SysTick
// off, masked or broken) cannot keep it fed however fast a stuck loop services.
void Watchdog::service(uint32_t now, uintptr_t caller) {
    if (!threadContext()) return;
    if (policy_.feeds(now)) {
        if (now != fedAt_) { IWDG1->KR = KeyRefresh; fedAt_ = now; }
        refreshWindow();
        return;
    }
    if (status_ & (Stalled | Halted)) return;
    stalled(now, caller);
}
void Watchdog::heartbeat() {
    if (!threadContext()) return;
    policy_.heartbeat(HAL_GetTick());
    __COMPILER_BARRIER(); // Stored before the tick's note is cleared, whatever the compiler would order.
    const bool ticked = tickWatch_.clear(); // After the heartbeat: the tick sees feeding and notes nothing new.
    if ((status_ & Stalled) || ticked) { // Progress after all, before the reset: the stall record no longer holds.
        status_ &= ~Stalled; boot_diagnostics.watchdog = status_;
        ResetRecord::forgetStall(ResetRecord::retained(), ThisImage);
    }
}
void Watchdog::progress() {
    if (threadContext()) policy_.progress(HAL_GetTick());
}
void Watchdog::expect(uint32_t ms) {
    if (threadContext()) policy_.expect(HAL_GetTick(), ms);
}
// Never fed again: recorded, then reset by the watchdog (fatal, stackOverflow).
[[noreturn]] static void halted(ResetRecord::Cause cause, uint32_t detail) {
    status_ |= Watchdog::Halted; boot_diagnostics.watchdog = status_; // First: the tick writes no stall over this.
    policy_.halt();
    __COMPILER_BARRIER(); // Both stored before the record is written.
    // Not over the other image's record, as a stall's is not: Recovery keeps the application's failure for the
    // application's next start, and its own end must not cost that one's addresses (fork #61).
    if (!ResetRecord::another(ResetRecord::retained(), ThisImage)) record(cause, 0, detail);
    // An end before start() (a malloc in a constructor, fork #61) must not wait for a watchdog nobody started:
    // a running one is unaffected, as in start().
    IWDG1->KR = KeyStart;
    while (true) __NOP();
}
[[noreturn]] void Watchdog::fatal(uint32_t error) { halted(ResetRecord::Cause::InitFailure, error); }
[[noreturn]] void Watchdog::stackOverflow(uint32_t survivedWords) { halted(ResetRecord::Cause::StackOverflow, survivedWords); }
void Watchdog::tick(uint32_t now, const uint32_t *frame) {
    // Running and not halted (a fatal end's own record stands; Halted is set before it is written).
    if ((status_ & (Configured | Halted)) != Configured || !tickWatch_.due(policy_, now)) return;
    const bool readable = ExceptionFrame::readable(reinterpret_cast<uintptr_t>(frame));
    tickPc_ = readable ? frame[6] : 0;
    if (ResetRecord::outlastsStall(ResetRecord::retained(), ThisImage)) return;
    record(ResetRecord::Cause::Stall, tickPc_, policy_.sinceProgress(now), readable ? frame[5] : 0);
}
[[noreturn]] void Watchdog::assertion(uintptr_t caller, uint32_t (*detail)()) {
    status_ |= Halted; boot_diagnostics.watchdog = status_; // The tick writes no stall over this.
    policy_.halt(); // Should reading the detail never end, the watchdog ends it.
    __COMPILER_BARRIER(); // Both stored before the record is written.
    record(ResetRecord::Cause::Assert, uint32_t(caller), 0);
    if (detail) record(ResetRecord::Cause::Assert, uint32_t(caller), detail());
    SystemReset::now();
}
void Watchdog::terminalFeed() {
    IWDG1->KR = KeyRefresh;
    refreshWindow();
}
uint32_t Watchdog::status() { return status_; }
const WatchdogPolicy &Watchdog::policy() { return policy_; }

// ResetReport names resetFlags' bits without the device header (host tests read it): the same bits.
static_assert(ResetReport::Brownout == RCC_RSR_BORRSTF && ResetReport::Pin == RCC_RSR_PINRSTF &&
              ResetReport::PowerOn == RCC_RSR_PORRSTF && ResetReport::Software == RCC_RSR_SFTRSTF &&
              ResetReport::Watchdog == RCC_RSR_IWDG1RSTF && ResetReport::Window == RCC_RSR_WWDG1RSTF,
              "ResetReport's flags are RCC_RSR's");
void ResetDiagnostics::capture(bool consume) {
    boot_diagnostics.resetFlags = RCC->RSR;
    auto &r = ResetRecord::retained();
    if (ResetRecord::valid(r)) {
        boot_diagnostics.lastCause = r.cause; boot_diagnostics.lastSource = r.source;
        boot_diagnostics.lastPc = r.pc; boot_diagnostics.lastLr = r.lr; boot_diagnostics.lastCfsr = r.cfsr;
        boot_diagnostics.lastHfsr = r.hfsr; boot_diagnostics.lastDetail = r.detail;
    }
    boot_diagnostics.lastStage = RunStage::stage(RunStage::retained());
    if (!consume) return;
    r.magic = 0;
    RunStage::at(RunStage::Start); // The application's run from here on.
    RCC->RSR |= RCC_RSR_RMVF;
    __DSB();
}
} // namespace openosc
