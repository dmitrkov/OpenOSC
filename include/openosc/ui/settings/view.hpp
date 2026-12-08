#pragma once
#include "openosc/data/memory.hpp"
#include "openosc/platform/diagnostics.hpp"
#include "openosc/settings/preferences.hpp"
#include "openosc/storage/nor_wear.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/settings/menu.hpp"
#include "openosc/ui/components/menu_content.hpp"
#include "openosc/ui/settings/properties.hpp"
#include "openosc/ui/editors/property_navigator.hpp"

namespace openosc {
struct DeviceInfo {
    uint32_t jedec = 0, capacity = 0, freeBytes = 0;
    bool storageReady = false;
    unsigned storageResult = 0, layoutResult = 0;
    const char *norError = nullptr;
    bool unprotected = false; // Mounted without the NOR journal: a cut can tear a block (fork #25).
    bool wearKnown = false;   // The NOR's erase counts (fork #27), on the protected volume.
    NorWear::Summary wear{};
    const char *recovery = nullptr; // The Recovery in flash's version (fork #39); nullptr: it carries none.
};
namespace ui {
struct TextCandidates;
class SettingsView {
public:
    SettingsView(lv_obj_t *parent, const MenuPalette &palette, MenuContent *content = nullptr) : content_(content), parent_(parent), palette_(palette) {}
    // The page's rows, the navigator's row on show; returns where its rows begin (for a choice list).
    int menu(const SettingsMenu &menu, const SettingsProperties &rows, const PropertyNavigator &navigator, const char *persistence);
    // run: this run's diagnostics, for the About page's line on how the previous run ended (fork #41,
    // "Reset: IWDG stack 0", ResetReport::brief); nullptr: no line. A parameter read here, not a DeviceInfo
    // member or a text of the caller's: the controller's members lie in main()'s frame and its settings
    // frame under every page.
    void information(const SettingsMenu &menu, const DeviceInfo &info, const volatile Diagnostics *run = nullptr);
    // Settings > Device > Memory (GitHub #458): the banks' static use, the application's Flash and the GUI heap.
    void memory(const SettingsMenu &menu, const MemoryReport &report);

private:
    lv_obj_t *text(const char *value, int x, int y, int width = 280, unsigned size = 12);
    lv_obj_t *text(const char *value, int x, int y, int width, const lv_font_t *font, int height);
    // The longest version of `candidates` that fits one line of `width` (IBM Plex 12, else 11 condensed).
    lv_obj_t *fitted(const TextCandidates &candidates, int x, int y, int width, int height, const char *component);
    void breadcrumb(const SettingsMenu &menu);
    MenuContent *content_;
    lv_obj_t *parent_;
    const MenuPalette &palette_;
};
} // namespace ui
} // namespace openosc
