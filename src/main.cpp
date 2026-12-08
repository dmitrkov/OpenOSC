#include "openosc/platform/watchdog.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/platform/handoff.hpp"
#include "openosc/platform/recovery_request.hpp"
#include "openosc/platform/reset_record.hpp"
#include "openosc/recovery/controller.hpp"
#include "openosc/update/crc32.hpp"
#include "openosc/update/recovery_info.hpp"

// This Recovery acts on the application's install request (RecoveryRequest::installSupported looks for it).
extern "C" __attribute__((section(".bootstrap.install_request"), used))
const uint32_t openosc_recovery_install_marker[4] = {
    openosc::RecoveryRequest::InstallMarker[0], openosc::RecoveryRequest::InstallMarker[1],
    openosc::RecoveryRequest::InstallMarker[2], openosc::RecoveryRequest::InstallMarker[3]};
// This Recovery's version, for the application's About page and SYST:REC:VERS? (fork #39).
static_assert(sizeof OPENOSC_VERSION <= openosc::RecoveryInfo::VersionBytes, "the version fills its record");
extern "C" __attribute__((section(".bootstrap.version"), used))
const openosc::RecoveryInfo::Record openosc_recovery_version = {
    {openosc::RecoveryInfo::Marker[0], openosc::RecoveryInfo::Marker[1], openosc::RecoveryInfo::Marker[2],
     openosc::RecoveryInfo::Marker[3]},
    OPENOSC_VERSION};

int main() {
    using namespace openosc;
    Display::takeBootFrame(); // Discard a marker left by an older app that did not consume it.
    if (!Board::initialize()) Watchdog::fatal(boot_diagnostics.error);
    Board::delay(30);
    const auto request = RecoveryRequest::take();
    // Recovery itself faulted or called malloc last time: its menu, not an auto-start into the same end (a fault
    // is taken once; the malloc's record stays for the application to report).
    const bool faulted = ResetRecord::takeRecoveryFault(ResetRecord::retained(), Watchdog::HeapFailure);
    const bool menuKeyHeld = (Keypad::read() & Keypad::F2) != 0;
    const bool recoveryRequested = menuKeyHeld || request.recovery || faulted;
    Display screen;
    UpdateOperation update(screen);
    bool logoShown = false;
#ifndef OPENOSC_RAM_TEST
    // Show the logo while CRC checks run. A damaged application still falls back to the menu.
    if (!recoveryRequested) logoShown = screen.initialize(true);
#endif
    boot_diagnostics.factoryCrc = Crc32::compute(reinterpret_cast<const void*>(layout::FactoryBase), layout::FactoryBytes);
#ifndef OPENOSC_RAM_TEST
    if (!recoveryRequested && update.installed()) {
        if (logoShown) screen.offerBootFrame();
        Handoff::jump(layout::VectorBase);
    }
#else
    (void)recoveryRequested;
#endif
    if (!logoShown && !screen.initialize(true)) {
        boot_diagnostics.error = 2;
        Watchdog::fatal(2);
    }
    boot_diagnostics.stage = 3;
    NorFlash nor;
    BlockDevice disk(nor);
    Filesystem fs(disk);
    UsbMassStorage usb(disk);
    FatCheckOperation fatCheck(disk, screen);
    RecoveryController controller(screen, nor, fs, usb, update, fatCheck, disk);
    if (request.install && !menuKeyHeld && !faulted) controller.installOnStart(request.name);
    controller.run(faulted);
}
