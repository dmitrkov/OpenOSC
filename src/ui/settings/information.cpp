#include "openosc/ui/settings/view.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/board/current.hpp"
#include "openosc/platform/reset_report.hpp"
#include <cstdio>

#ifndef OPENOSC_VERSION
#define OPENOSC_VERSION "development"
#endif
namespace openosc::ui {
void SettingsView::information(const SettingsMenu &menu, const DeviceInfo &info, const volatile Diagnostics *run) {
    breadcrumb(menu);
    if (menu.page() == SettingsPage::About) {
        // Five lines at the storage page's pitch: the fifth does not fit under the four at 28 pixels.
        text("OpenOSC " OPENOSC_VERSION, 12, 54, 280, 14);
        text(board::Current::AboutText, 12, 80, 280, 14);
        text("LVGL 9.6.0", 12, 104);
        char line[48]; // One line at a time: text() copies it.
        if (info.recovery) std::snprintf(line, sizeof line, "Recovery %s", info.recovery);
        text(info.recovery ? line : tr(TextId::AboutRecoveryUnknown), 12, 128); // Fork #39.
        if (run) { // How the previous run ended (fork #41): "Reset: IWDG stack 0".
            const int head = std::snprintf(line, sizeof line, "Reset: ");
            ResetReport::of(*run).brief(line + head, sizeof line - size_t(head));
            text(line, 12, 152);
        }
        return;
    }
    char value[96];
    i18n::format<TextId::StorageNor>(value, sizeof value, i18n::Integer(long(info.capacity / 1048576)));
    text(value, 12, 54, 280, 14);
    std::snprintf(value, sizeof value, "JEDEC: %06lX", static_cast<unsigned long>(info.jedec));
    text(value, 12, 80);
    if (!info.storageReady) {
        if (info.norError) {
            text(tr(TextId::StorageNorUnavailable), 12, 104);
            text(info.norError, 12, 128);
        } else {
            i18n::format<TextId::StorageMountFailed>(value, sizeof value, i18n::Integer(info.storageResult));
            text(value, 12, 104);
        }
        return;
    }
    const bool full = !info.storageResult && !info.freeBytes;
    text(tr(full ? TextId::StorageFull : TextId::StorageFatMounted), 12, 104);
    if (info.storageResult) {
        i18n::format<TextId::StorageFreeFailed>(value, sizeof value, i18n::Integer(info.storageResult));
    } else {
        i18n::format<TextId::StorageFree>(value, sizeof value, i18n::Integer(long(info.freeBytes / 1024)));
    }
    text(value, 12, 128);
    // The page's last line: the folders' failure first; else the unprotected notice (fork #25), or on the
    // protected volume the NOR wear (fork #27): the most worn block's erases, their share of the rating and
    // its number, or the errors with the share.
    constexpr int y = 152;
    if (info.layoutResult) {
        i18n::format<TextId::StorageLayoutFailed>(value, sizeof value, i18n::Integer(info.layoutResult));
        text(value, 12, y);
    } else if (info.unprotected) text(tr(TextId::StorageNotProtected), 12, y, 280, 14);
    else if (info.wearKnown) {
        const i18n::Integer count(long(info.wear.maxErases)), percent(long(info.wear.percent())), errors(long(info.wear.errors));
        char block[20]; // Room for any unsigned long in hex: 3 digits for the 4096 blocks.
        std::snprintf(block, sizeof block, "%03lX", static_cast<unsigned long>(info.wear.block));
        if (info.wear.errors) i18n::format<TextId::StorageWearErrors>(value, sizeof value, errors, percent);
        else i18n::format<TextId::StorageWear>(value, sizeof value, count, percent, block);
        text(value, 12, y, 280, 14);
    }
}
} // namespace openosc::ui
