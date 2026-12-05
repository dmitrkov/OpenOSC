#include "openosc/recovery/screens.hpp"

namespace openosc {
void RecoveryScreens::fatReport(const fat::Report& r) {
    const bool restore = r.blocked() && r.mirrorRestorable;
    frame("FAT CHECK REPORT", restore ? "MENU=RESTORE OPTIONS  F4=BACK"
                              : r.blocked() || !r.fixes() ? "MENU=RETURN  F4=BACK" : "MENU=REPAIR OPTIONS  F4=BACK");
    screen_.text(8, 36, "FAT:"); screen_.number(38, 36, r.bits);
    screen_.text(84, 36, restore ? "FAT COPY RESTORE AVAILABLE" : r.blocked() ? "REPAIR ON PC REQUIRED"
                         : r.fixes() ? "REPAIR AVAILABLE" : "CLEAN",
                 restore ? Display::Cyan : r.blocked() ? Display::Red : r.fixes() ? Display::Cyan : Display::Green);
    const char* labels[] = {"FILES / DIRECTORIES:", "ERASED DIRECTORY ENTRIES:", "UNLINKED CLUSTERS:",
                           "CHAIN / ENTRY ERRORS:", "FAT COPY MISMATCHES:", "METADATA FIXES:", "FREE CLUSTERS:"};
    const uint32_t values[] = {r.files, r.erasedEntries, r.lostClusters, r.chainErrors + r.invalidEntries,
                              r.mirrorErrors, r.directorySizes + r.longChains + r.dirty + r.label + r.info, r.freeClusters};
    for (unsigned i = 0; i < sizeof values / sizeof *values; ++i) {
        screen_.text(8, 58 + i * 18, labels[i]); screen_.number(182, 58 + i * 18, values[i]);
    }
    screen_.text(222, 58, "/"); screen_.number(236, 58, r.directories);
    screen_.text(8, 196, "CHECK DOES NOT WRITE TO THE DISK.");
    screen_.present();
}
void RecoveryScreens::fatRepairConfirm(const fat::Report& r, bool yes) {
    confirm("REPAIR FAT?", "FILESYSTEM METADATA WILL BE CHANGED.", yes);
    screen_.text(8, 64, "UNLINKED FOLDERS:"); screen_.number(122, 64, r.lostDirectories);
    screen_.text(160, 64, "FILES:"); screen_.number(204, 64, r.lostFiles);
    screen_.text(8, 80, r.restoresOpenosc ? "/OPENOSC GOES BACK IN PLACE." : "NOTHING THAT HOLDS DATA IS FREED.");
    screen_.text(8, 96, "LOST DATA GOES TO FOUND.NNN AND FILENNNN.CHK.");
    screen_.text(8, 112, "KEEP POWER ON UNTIL COMPLETE.", Display::Red);
    screen_.present();
}
void RecoveryScreens::fatMirrorConfirm(const fat::Report& r, bool yes) {
    confirm("RESTORE FAT COPY?", "DAMAGED FAT SECTORS WILL BE REWRITTEN.", yes);
    screen_.text(8, 64, "SECTORS WITH ERASED PAGES:"); screen_.number(176, 64, r.erasedFatSectors);
    screen_.text(8, 84, "EACH IS COPIED FROM THE INTACT FAT COPY.");
    screen_.text(8, 104, "KEEP POWER ON UNTIL COMPLETE.", Display::Red);
    screen_.present();
}
void RecoveryScreens::fatFormatConfirm(bool yes) {
    confirm("FORMAT EXTERNAL DISK?","ALL FILES AND USER ZERO WILL BE LOST",yes);
    screen_.text(8,64,"FACTORY / RECOVERY / APPLICATION ARE KEPT.");
    screen_.text(8,84,"KEEP POWER ON UNTIL COMPLETE.",Display::Red);
    screen_.present();
}
}
