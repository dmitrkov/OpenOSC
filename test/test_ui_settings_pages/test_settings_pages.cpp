// Every Settings page in every language, drawn by the real views (ui::SettingsView, MenuRow,
// PropertyRows) with the firmware's fonts, page by page of rows, and the Language list open:
// - no setting, value or title is cut (TextDiagnostics: no critical overflow, no clipped label);
// - every visible label stays inside the 320x240 screen and its parent;
// - names that end in an ellipsis are listed (allowed for names, never for values).
// With OPENOSC_SCREENSHOTS=<directory>, every page is also written there as settings-<code>-<n>.bmp.
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/platform/reset_report.hpp"
#include "openosc/settings/preferences_json.hpp"
#include "openosc/ui/components/menu_palette.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/editors/property_navigator.hpp"
#include "openosc/ui/settings/menu.hpp"
#include "openosc/ui/settings/properties.hpp"
#include "openosc/ui/settings/view.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unity.h>

using namespace openosc;

namespace {
lv_display_t *display;
uint16_t pixels[320 * 240];
lv_obj_t *menu;
unsigned shots = 0, clipped = 0, ellipses = 0;
std::string failures;

void flush(lv_display_t *d, const lv_area_t *area, uint8_t *data) {
    const auto *source = reinterpret_cast<const uint16_t *>(data);
    for (int y = area->y1; y <= area->y2; ++y)
        for (int x = area->x1; x <= area->x2; ++x) pixels[y * 320 + x] = *source++;
    lv_display_flush_ready(d);
}
void bmp(const std::string &path) { // 24-bit BMP, bottom-up rows.
    auto *file = std::fopen(path.c_str(), "wb");
    if (!file) return;
    const uint32_t row = 320 * 3, size = 54 + row * 240;
    const uint8_t header[54] = {'B', 'M', uint8_t(size), uint8_t(size >> 8), uint8_t(size >> 16), 0, 0, 0, 0, 0, 54, 0, 0, 0,
                                40, 0, 0, 0, 0x40, 1, 0, 0, 240, 0, 0, 0, 1, 0, 24, 0};
    std::fwrite(header, 1, sizeof header, file);
    for (int y = 239; y >= 0; --y)
        for (int x = 0; x < 320; ++x) {
            const uint16_t p = pixels[y * 320 + x];
            const uint8_t bgr[3] = {uint8_t((p & 0x1F) << 3), uint8_t(((p >> 5) & 0x3F) << 2), uint8_t((p >> 11) << 3)};
            std::fwrite(bgr, 1, 3, file);
        }
    std::fclose(file);
}
bool visible(lv_obj_t *o) {
    for (; o; o = lv_obj_get_parent(o)) if (lv_obj_is_hidden(o)) return false;
    return true;
}
void labels(lv_obj_t *object, const char *where) {
    if (!visible(object)) return;
    if (lv_obj_check_type(object, &lv_label_class)) {
        const char *text = lv_label_get_text(object);
        lv_area_t area, parent;
        lv_obj_get_coords(object, &area);
        lv_obj_get_coords(lv_obj_get_parent(object), &parent);
        const auto *font = lv_obj_get_style_text_font(object, LV_PART_MAIN);
        const bool wraps = lv_label_get_long_mode(object) == LV_LABEL_LONG_MODE_WRAP;
        const int w = lv_obj_get_content_width(object), h = lv_obj_get_content_height(object);
        const auto size = ui::TextFit::measure(text, font, wraps ? w : LV_COORD_MAX);
        const bool dots = lv_label_get_long_mode(object) == LV_LABEL_LONG_MODE_DOTS;
        if (text && *text && lv_obj_get_style_width(object, LV_PART_MAIN) != LV_SIZE_CONTENT && (size.x > w || (wraps && size.y > h))) {
            if (dots) ++ellipses;
            else { ++clipped; failures += std::string(where) + ": clipped \"" + text + "\"\n"; }
        }
        if (area.x1 < 0 || area.y1 < 0 || area.x2 >= 320 || area.y2 >= 240 ||
            (!lv_obj_is_overflow_visible(lv_obj_get_parent(object)) &&
             (area.x1 < parent.x1 || area.y1 < parent.y1 || area.x2 > parent.x2 || area.y2 > parent.y2))) {
            ++clipped;
            failures += std::string(where) + ": outside \"" + (text ? text : "") + "\"\n";
        }
    }
    for (unsigned i = 0; i < lv_obj_get_child_count(object); ++i) labels(lv_obj_get_child(object, int32_t(i)), where);
}
void shot(const char *where) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    labels(lv_screen_active(), where);
    ++shots;
    if (const char *directory = std::getenv("OPENOSC_SCREENSHOTS"))
        bmp(std::string(directory) + "/settings-" + i18n::code(i18n::language()) + "-" + std::to_string(shots) + ".bmp");
}
// Settings > Device > Memory as the ZT703S links it (GitHub #458): DTCM to its stack, a full AXI,
// AHB and SRAM4, ITCM's null guard and DTCM's shared records counted as used, Flash with the image's
// header and trailer, and the GUI heap's pool in AXI.
MemoryReport memoryReport(bool heap) {
    MemoryReport report;
    const struct { const char *name; uint32_t bank, bytes, origin, end, limit; bool stack; } banks[] = {
        {"DTCM", 0x20000000, 128u << 10, 0x20000000, 0x200139b8, 0x2001ff00, true},
        {"AXI", 0x24000000, 1024u << 10, 0x24000000, 0x240fffe0, 0x24100000, false},
        {"AHB", 0x30000000, 128u << 10, 0x30000000, 0x30020000, 0x30020000, false},
        {"SRAM4", 0x38000000, 32u << 10, 0x38000000, 0x38008000, 0x38008000, false},
        {"ITCM", 0, 64u << 10, 0x400, 0xfe10, 0x10000, false},
        {"Flash", 0x08040000, 0x1c0000, 0x08040400, 0x081c7060, 0x08200000, false},
    };
    for (const auto &b : banks) {
        MemoryRegion region;
        TEST_ASSERT_TRUE(MemoryRegion::of(region, b.name, b.bank, b.bytes, b.origin, b.end, b.limit, b.stack));
        TEST_ASSERT_TRUE(report.add(region));
    }
    report.heapBank = "AXI";
    report.heapValid = heap;
    if (heap) report.heap = {61160, 23400, 43100, 37760, 30720, 19};
    return report;
}
// The fixture's menu colours, on the menu box as ApplicationView::menuFrame puts them: its labels inherit the text colour.
ui::MenuPalette fixturePalette() {
    ui::MenuPalette palette;
    palette.surface = 0x0f172a; palette.frame = 0x334155; palette.text = 0xe2e8f0; palette.secondary = 0x94a3b8;
    palette.selection = 0x1e293b; palette.accent = 0x38bdf8; palette.track = 0x334155; palette.knob = 0xe2e8f0; palette.knobOn = 0x0f172a;
    return palette;
}
// The texts of the labels drawn in the menu, in drawing order.
std::vector<std::string> menuTexts() {
    std::vector<std::string> texts;
    for (unsigned i = 0; i < lv_obj_get_child_count(menu); ++i) {
        auto *child = lv_obj_get_child(menu, int32_t(i));
        if (lv_obj_check_type(child, &lv_label_class)) texts.emplace_back(lv_label_get_text(child));
    }
    return texts;
}
void page(ui::SettingsMenu &settings, const Preferences &prefs, const ui::MenuPalette &palette) {
    char where[96];
    for (unsigned row = 0; row < settings.count() || (!settings.count() && row == 0); row += 4) {
        lv_obj_clean(menu);
        ui::PropertyNavigator navigator;
        navigator.reset(row);
        const ui::SettingsProperties rows(settings, prefs, prefs.scope.runMode);
        if (settings.page() == ui::SettingsPage::Memory) { // Without a GUI heap reading too (no display).
            ui::SettingsView(menu, palette).memory(settings, memoryReport(false));
            std::snprintf(where, sizeof where, "%s %s without heap", i18n::code(i18n::language()), settings.title());
            shot(where);
            lv_obj_clean(menu);
            ui::SettingsView(menu, palette).memory(settings, memoryReport(true));
            std::snprintf(where, sizeof where, "%s %s row %u", i18n::code(i18n::language()), settings.title(), row);
            shot(where);
            break;
        }
        if (settings.information()) {
            // The storage page's last line in each of its states: a volume the journal does not cover
            // (fork #25); the most worn block (fork #27) with the widest counts it may show, without errors
            // and with them.
            openosc::NorWear::Summary wear;
            wear.maxErases = 999999;
            wear.block = 0xfff;
            const DeviceInfo base{0x852018, 16u << 20, 12000u << 10, true};
            DeviceInfo unprotected = base, worn = base, failing = base;
            unprotected.unprotected = true;
            worn.wearKnown = failing.wearKnown = true;
            worn.wear = failing.wear = wear;
            failing.wear.errors = 99999;
            // About: the Recovery's version (fork #39), the longest the record holds; the others, none.
            failing.recovery = "0.23.188-dk.999-abcdefghijklmno"; // 31 characters and the NUL.
            for (const DeviceInfo *info : {&unprotected, &worn, &failing}) {
                lv_obj_clean(menu);
                // With it, how the previous run ended (fork #41), the longest ResetReport::brief: "Reset:
                // POWER stack 4294967295" (RCC_RSR PORRSTF, a StackOverflow record).
                openosc::Diagnostics run = {};
                run.resetFlags = openosc::ResetReport::PowerOn;
                run.lastCause = uint32_t(openosc::ResetRecord::Cause::StackOverflow);
                run.lastDetail = 0xffffffff;
                ui::SettingsView(menu, palette).information(settings, *info, info == &failing ? &run : nullptr);
                std::snprintf(where, sizeof where, "%s %s state %u", i18n::code(i18n::language()), settings.title(),
                              unsigned(info == &unprotected ? 0 : info == &worn ? 1 : 2));
                shot(where);
            }
            break;
        }
        ui::SettingsView(menu, palette).menu(settings, rows, navigator, tr(TextId::MsgSavesWhenSettingsCloses));
        std::snprintf(where, sizeof where, "%s %s row %u", i18n::code(i18n::language()), settings.title(), row);
        shot(where);
    }
}
void walk(ui::SettingsMenu &settings, const Preferences &prefs, const ui::MenuPalette &palette, unsigned depth) {
    page(settings, prefs, palette);
    if (depth > 4) return;
    for (unsigned row = 0; row < settings.count(); ++row) {
        if (settings.entry(row).child == ui::SettingsPage::Count) continue;
        settings.enter(row);
        walk(settings, prefs, palette, depth + 1);
        settings.back();
    }
}
} // namespace

void setUp() {}
void tearDown() { i18n::select(i18n::English); }

void test_short_settings_path_uses_ascii_ellipsis() {
    ui::SettingsMenu settings;
    settings.open(ui::SettingsPage::ScopeKeys, ui::SettingsAction::AutoKey);
    char path[96];
    TEST_ASSERT_EQUAL_UINT(1, settings.path(path, sizeof path, 1));
    TEST_ASSERT_EQUAL_INT(0, std::strncmp(path, "... / ", 6));
}

// Settings > Device > Memory (GitHub #458): next to Storage, read-only like it, and each bank's static use
// counts the bytes outside its linker region (guards, headers, shared records) without the heap again.
void test_memory_page_accounting() {
    ui::SettingsMenu settings;
    settings.open(ui::SettingsPage::Device, ui::SettingsAction::Storage);
    TEST_ASSERT_EQUAL(int(ui::SettingsPage::Memory), int(settings.entry(settings.selected() + 1).child));
    settings.enter(settings.selected() + 1);
    TEST_ASSERT_EQUAL(int(ui::SettingsPage::Memory), int(settings.page()));
    TEST_ASSERT_TRUE(settings.information());
    TEST_ASSERT_TRUE(settings.back());
    TEST_ASSERT_EQUAL(int(ui::SettingsPage::Device), int(settings.page()));

    const auto report = memoryReport(true);
    TEST_ASSERT_EQUAL_UINT(6, report.count);
    const auto &dtcm = report.regions[0], &axi = report.regions[1], &itcm = report.regions[4], &flash = report.regions[5];
    TEST_ASSERT_TRUE(dtcm.stack);
    TEST_ASSERT_EQUAL_UINT32(0x2001ff00 - 0x200139b8, dtcm.free());          // The main stack's room.
    TEST_ASSERT_EQUAL_UINT32(0x139b8 + 256, dtcm.used);                      // With the reset and Recovery records.
    TEST_ASSERT_EQUAL_UINT32(32, axi.free());                                // The GUI heap's pool is inside, not added.
    TEST_ASSERT_EQUAL_UINT32(1024 + (0xfe10 - 0x400), itcm.used);            // With the unused first 1 KiB.
    TEST_ASSERT_EQUAL_UINT32(1024 + (0x081c7060 - 0x08040400), flash.used);  // Header, program and trailer.
    TEST_ASSERT_EQUAL_UINT32(0x08200000 - 0x081c7060, flash.free());
    TEST_ASSERT_EQUAL_UINT32(0x1c0000, flash.size);
    uint32_t total = 0;
    for (unsigned i = 0; i < report.count; ++i) total += report.regions[i].used + report.regions[i].free();
    TEST_ASSERT_EQUAL_UINT32((128u + 1024 + 128 + 32 + 64) * 1024 + 0x1c0000, total);

    // Drawn: AXI's 32 free bytes stay visibly nonzero, a full bank (AHB) reads zero.
    settings.open(ui::SettingsPage::Memory, ui::SettingsAction::None);
    lv_obj_clean(menu);
    ui::SettingsView(menu, fixturePalette()).memory(settings, report);
    auto texts = menuTexts();
    const auto row = [&](const char *name) {
        for (size_t i = 0; i + 3 < texts.size(); ++i)
            if (texts[i] == name) return std::vector<std::string>(texts.begin() + long(i) + 1, texts.begin() + long(i) + 4);
        return std::vector<std::string>();
    };
    TEST_ASSERT_TRUE(row("AXI") == (std::vector<std::string>{"1023.969", "0.031", "1024.000"}));
    TEST_ASSERT_TRUE(row("AHB") == (std::vector<std::string>{"128.000", "0.000", "128.000"}));
    TEST_ASSERT_TRUE(row("Flash") == (std::vector<std::string>{"1564.094", "227.906", "1792.000"}));
    lv_obj_clean(menu);

    // Used and free add up to the size as shown. 1601600 and 233408 bytes are 1564062.5 and 227937.5
    // thousandths of a KiB: each rounded by itself, they came to 0.001 KiB more than the 1792.000 beside them.
    MemoryRegion halves;
    TEST_ASSERT_TRUE(MemoryRegion::of(halves, "Flash", 0x08040000, 0x1c0000, 0x08040400, 0x081c7040, 0x08200000));
    TEST_ASSERT_EQUAL_UINT32(1601600, halves.used);
    TEST_ASSERT_EQUAL_UINT32(233408, halves.free());
    MemoryReport rounded;
    TEST_ASSERT_TRUE(rounded.add(halves));
    ui::SettingsView(menu, fixturePalette()).memory(settings, rounded);
    texts = menuTexts();
    TEST_ASSERT_TRUE(row("Flash") == (std::vector<std::string>{"1564.062", "227.938", "1792.000"}));
    lv_obj_clean(menu);

    MemoryRegion untouched;
    TEST_ASSERT_FALSE(MemoryRegion::of(untouched, "X", 0x1000, 0x100, 0x1000, 0x1200, 0x1100)); // End past the limit.
    TEST_ASSERT_FALSE(MemoryRegion::of(untouched, "X", 0x1000, 0x100, 0x0f00, 0x1000, 0x1100)); // Origin below the bank.
    TEST_ASSERT_FALSE(MemoryRegion::of(untouched, "X", 0x1000, 0x100, 0x1000, 0x1000, 0x1200)); // Limit past the bank.
    TEST_ASSERT_EQUAL_STRING("", untouched.name);
    MemoryReport full;
    for (unsigned i = 0; i < MemoryReport::Capacity; ++i) TEST_ASSERT_TRUE(full.add(dtcm));
    TEST_ASSERT_FALSE(full.add(dtcm));
}

void test_every_settings_page_in_every_language() {
    const auto palette = fixturePalette();
    ui::TextDiagnostics::clear();
    for (unsigned l = 0; l < i18n::languageCount(); ++l) {
        TEST_ASSERT_TRUE(i18n::select(uint8_t(l)));
        Preferences prefs;
        prefs.language = uint8_t(l);
        ui::SettingsMenu settings;
        settings.open();
        walk(settings, prefs, palette, 0);
        for (unsigned option = 1; option < 4; ++option) { // Adjustment pop-ups' other values: DMM, Scope, Both (GitHub #418).
            Preferences chosen = prefs;
            settings.open(ui::SettingsPage::Display, ui::SettingsAction::AdjustmentPopups);
            ui::SettingsProperties choices(settings, chosen, chosen.scope.runMode);
            TEST_ASSERT_TRUE(choices.choose(settings.selected(), option));
            page(settings, choices.preferences(), palette);
        }
        settings.open(); // The Language list open, in each language's own name.
        unsigned row = 0;
        while (settings.entry(row).action != ui::SettingsAction::Language) ++row;
        ui::PropertyNavigator navigator;
        navigator.reset(row);
        ui::SettingsProperties rows(settings, prefs, prefs.scope.runMode);
        TEST_ASSERT_EQUAL(int(ui::PropertyNavigator::Outcome::None), int(navigator.keys(Keypad::Menu, rows)));
        TEST_ASSERT_EQUAL(int(ui::PropertyNavigator::Mode::Choice), int(navigator.mode()));
        char name[48];
        for (unsigned i = 0; i < i18n::languageCount(); ++i) {
            rows.optionName(row, i, name, sizeof name);
            TEST_ASSERT_EQUAL_STRING(i18n::nativeName(uint8_t(i)), name);
        }
    }
    unsigned critical = 0;
    for (unsigned i = 0; i < ui::TextDiagnostics::count(); ++i) {
        const auto &r = ui::TextDiagnostics::at(i);
        if (r.outcome == ui::TextChoice::Outcome::Overflow) {
            ++critical;
            failures += std::string(i18n::code(r.language)) + " " + r.component + ": does not fit \"" + r.text + "\"\n";
        }
        if (r.outcome == ui::TextChoice::Outcome::Ellipsis)
            std::printf("ellipsis (allowed for a name): %s %s \"%s\"\n", i18n::code(r.language), r.component, r.text);
    }
    std::printf("%u Settings pages drawn in %u languages, %u labels ended in an ellipsis\n", shots, i18n::languageCount(), ellipses);
    TEST_ASSERT_GREATER_THAN_UINT(20 * i18n::languageCount(), shots);
    if (critical || clipped) TEST_FAIL_MESSAGE(failures.c_str());
}

void test_dmm_function_memory_setting_round_trip() {
    using Page = ui::SettingsPage;
    using Action = ui::SettingsAction;
    ui::SettingsMenu settings;
    settings.open(Page::Display, Action::MeterRememberFunction);
    const auto row = settings.selected();
    TEST_ASSERT_EQUAL(int(Action::MeterRememberFunction), int(settings.entry(row).action));

    Preferences initial, decoded;
    ui::SettingsProperties rows(settings, initial, initial.scope.runMode);
    TEST_ASSERT_EQUAL(int(ui::PropertyKind::Toggle), int(rows.kind(row)));
    TEST_ASSERT_EQUAL_UINT(0, rows.option(row));
    static char json[PreferencesJson::MaxBytes + 1];
    for (unsigned option : {1u, 0u}) {
        TEST_ASSERT_TRUE(rows.choose(row, option));
        const size_t bytes = PreferencesJson::encode(rows.preferences(), json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_EQUAL(option != 0, std::strstr(json, "\"remember_function\"") != nullptr);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL(option != 0, decoded.meterRememberFunction);
    }
}

// The Wireless Module's power as the user left it (bve#443, fork #52): companion.power, written only while it
// is on, so default settings and older files stay as they were. Absent, or not a boolean: off, and never a
// reason to refuse the file. The module keeps its own Wi-Fi mode (fork #9): upstream's companion.wifi_mode
// and companion.installed are read past and not kept.
void test_companion_power_round_trip() {
    Preferences values, decoded;
    static char json[PreferencesJson::MaxBytes + 1];
    size_t bytes = PreferencesJson::encode(values, json, sizeof json);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    TEST_ASSERT_NULL(std::strstr(json, "\"companion\""));
    values.setCompanionPower(true);
    TEST_ASSERT_TRUE(values.companionPower());
    bytes = PreferencesJson::encode(values, json, sizeof json);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    TEST_ASSERT_NOT_NULL(std::strstr(json, "\"companion\""));
    TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
    TEST_ASSERT_TRUE(decoded.companionPower());
    TEST_ASSERT_TRUE(decoded.valid());
    values.setCompanionPower(false);
    TEST_ASSERT_EQUAL_UINT8(0, values.companionState);
    const char upstream[] = R"({"schema":1,"display":{"brightness":41},"companion":{"power":true,"wifi_mode":"access_point","installed":true}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(upstream, sizeof upstream - 1, decoded));
    TEST_ASSERT_EQUAL_UINT8(1, decoded.companionState); // The power bit alone.
    TEST_ASSERT_EQUAL_UINT(41, decoded.brightness);
    for (const char *odd : {R"({"schema":1,"display":{"brightness":42},"companion":{"power":"yes"}})",
                            R"({"schema":1,"display":{"brightness":42},"companion":7})"}) {
        TEST_ASSERT_TRUE(PreferencesJson::parse(odd, std::strlen(odd), decoded));
        TEST_ASSERT_FALSE(decoded.companionPower());
        TEST_ASSERT_EQUAL_UINT(42, decoded.brightness);
    }
}

// companion.upload (fork #47): the module sent files when it last reported, kept so that a file written while
// the module is off can be told to wait for it. Written only while set, beside or without companion.power;
// not a boolean: off.
void test_companion_upload_round_trip() {
    Preferences values, decoded;
    static char json[PreferencesJson::MaxBytes + 1];
    values.setCompanionUpload(true);
    TEST_ASSERT_TRUE(values.companionUpload());
    TEST_ASSERT_FALSE(values.companionPower());
    size_t bytes = PreferencesJson::encode(values, json, sizeof json);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    TEST_ASSERT_NOT_NULL(std::strstr(json, "\"upload\""));
    TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
    TEST_ASSERT_TRUE(decoded.companionUpload());
    TEST_ASSERT_FALSE(decoded.companionPower());
    values.setCompanionPower(true);
    values.setCompanionUpload(false);
    TEST_ASSERT_TRUE(values.companionPower());
    bytes = PreferencesJson::encode(values, json, sizeof json);
    TEST_ASSERT_NULL(std::strstr(json, "\"upload\""));
    TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
    TEST_ASSERT_FALSE(decoded.companionUpload());
    TEST_ASSERT_TRUE(decoded.companionPower());
    const char odd[] = R"({"schema":1,"display":{"brightness":42},"companion":{"upload":1}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(odd, sizeof odd - 1, decoded));
    TEST_ASSERT_FALSE(decoded.companionUpload());
}

// utc_offset_minutes (bve#455, fork #60): Settings > Wireless Module > Time zone as upstream keeps it, the
// offset in minutes. Written only away from UTC, so default settings and older files stay as they were.
// Absent, not a whole number or not a civil time zone's offset (a hand-edited file): UTC, and never a
// reason to refuse the file.
void test_time_zone_round_trip() {
    Preferences values, decoded;
    static char json[PreferencesJson::MaxBytes + 1];
    size_t bytes = PreferencesJson::encode(values, json, sizeof json);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    TEST_ASSERT_NULL(std::strstr(json, "\"utc_offset_minutes\""));
    struct Zone { int8_t quarters; long minutes; };
    for (const Zone zone : {Zone{8, 120}, Zone{-14, -210}, Zone{23, 345}, Zone{-48, -720}, Zone{56, 840}}) {
        values.utcOffsetQuarters = zone.quarters;
        TEST_ASSERT_TRUE(values.valid());
        bytes = PreferencesJson::encode(values, json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        const char *key = std::strstr(json, "\"utc_offset_minutes\"");
        TEST_ASSERT_NOT_NULL(key);
        TEST_ASSERT_EQUAL_INT(zone.minutes, std::strtol(std::strchr(key, ':') + 1, nullptr, 10)); // Minutes, as upstream writes it.
        decoded = Preferences();
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL_INT8(zone.quarters, decoded.utcOffsetQuarters);
    }
    values.utcOffsetQuarters = 1; // +00:15: a multiple of the step, but no zone has it.
    TEST_ASSERT_FALSE(values.valid());

    const char utc[] = R"({"schema":1,"display":{"brightness":41}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(utc, sizeof utc - 1, decoded));
    TEST_ASSERT_EQUAL_INT8(0, decoded.utcOffsetQuarters);
    for (const char *odd : {R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":61})",
                            R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":15})",
                            R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":-900})",
                            R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":900})",
                            R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":99999999999})",
                            R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":7.5})",
                            R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":"120"})",
                            R"({"schema":1,"display":{"brightness":42},"utc_offset_minutes":{"minutes":120}})"}) {
        decoded = Preferences();
        TEST_ASSERT_TRUE_MESSAGE(PreferencesJson::parse(odd, std::strlen(odd), decoded), odd);
        TEST_ASSERT_EQUAL_INT8_MESSAGE(0, decoded.utcOffsetQuarters, odd);
        TEST_ASSERT_EQUAL_UINT(42, decoded.brightness);
        TEST_ASSERT_TRUE(decoded.valid());
    }
}

// A file as long as upstream may write is read: bve#443 raised the limit from 4624 to 4704 bytes for the room
// its companion object takes, bve#455 to 4800 with the time zone, and bve#516 to 5000 for a compact file
// with the DMM's options. A longer one is refused, as before.
void test_a_settings_file_of_upstream_s_size_is_read() {
    constexpr size_t Upstream = 5000;
    static char json[Upstream + 1];
    const char head[] = R"({"schema":1,"display":{"brightness":41},"companion":{"power":true})";
    std::memset(json, ' ', sizeof json);
    std::memcpy(json, head, sizeof head - 1);
    json[Upstream - 1] = '}';
    Preferences decoded;
    TEST_ASSERT_TRUE(PreferencesJson::parse(json, Upstream, decoded));
    TEST_ASSERT_TRUE(decoded.companionPower());
    TEST_ASSERT_EQUAL_UINT(41, decoded.brightness);
    json[Upstream - 1] = ' ';
    json[Upstream] = '}';
    TEST_ASSERT_FALSE(PreferencesJson::parse(json, Upstream + 1, decoded));
}

// The settings file as saved (bve#516): pretty within 4800 bytes, byte for byte as before, so builds that
// refuse a longer file still read it; the newer language a build before it wrote stays (fork #17); asked
// for less room than a whole file, nothing.
void test_settings_file_is_saved_as_before() {
    static char file[PreferencesJson::MaxBytes + 1], pretty[PreferencesJson::MaxBytes + 1];
    Preferences values;
    TEST_ASSERT_EQUAL_UINT(0, PreferencesJson::encodeFile(values, file, PreferencesJson::MaxBytes));
    const size_t bytes = PreferencesJson::encodeFile(values, file, sizeof file, "pl");
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    TEST_ASSERT_LESS_OR_EQUAL_UINT(4800, bytes);
    TEST_ASSERT_EQUAL_UINT(bytes, PreferencesJson::encode(values, pretty, 4801, true, "pl"));
    TEST_ASSERT_EQUAL_MEMORY(pretty, file, bytes);
    TEST_ASSERT_NOT_NULL(std::strstr(file, "\"language\": \"pl\""));
}

// The fork's longest settings as measured (.temp budget): every Scope and DMM role customized, its own keys too (a
// newer firmware's language, the module's power and upload, a time zone) and a 24 h trend. Past 4800
// bytes pretty, it is compact within them (about 3.9 KB without upstream's newer decoders), byte for byte
// as before; the parse document's pool reads it back whole.
void test_the_longest_settings_file_is_saved_and_read() {
    static char file[PreferencesJson::MaxBytes + 1];
    Preferences values, decoded;
    for (unsigned i = 0; i < MeterAppearance::Roles; ++i) {
        values.meter.appearance.roles[i].setColor(ColorValue::custom(0x123456 + i));
        if (MeterAppearanceCatalog::role(MeterRole(i)).fonts) values.meter.appearance.roles[i].font = 0;
        if (MeterAppearanceCatalog::role(MeterRole(i)).styles) values.meter.appearance.roles[i].style = 0;
    }
    for (unsigned i = 0; i < ScopeAppearance::Roles; ++i) values.scope.appearance.roles[i] = ColorValue::custom(0x654321 + i);
    values.meter.voltageWarning = {false, 250, 250};
    values.meter.voltageWarningColor = ColorCatalog::Graphite;
    values.meter.trendSpan = 11;
    values.setCompanionPower(true);
    values.setCompanionUpload(true);
    values.utcOffsetQuarters = -14;
    TEST_ASSERT_TRUE(values.valid());
    const char foreign[] = "zh-Hant-TW";
    static_assert(sizeof foreign <= PreferencesJson::ForeignLanguageBytes);
    static char before[PreferencesJson::MaxBytes + 1];
    const size_t bytes = PreferencesJson::encodeFile(values, file, sizeof file, foreign);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    TEST_ASSERT_LESS_OR_EQUAL_UINT(PreferencesJson::PrettyBytes, bytes);
    TEST_ASSERT_NULL(std::memchr(file, '\n', bytes)); // Pretty did not fit.
    TEST_ASSERT_EQUAL_UINT(bytes, PreferencesJson::encode(values, before, PreferencesJson::PrettyBytes + 1, true, foreign));
    TEST_ASSERT_EQUAL_MEMORY(before, file, bytes);
    char language[PreferencesJson::ForeignLanguageBytes] = {};
    TEST_ASSERT_TRUE(PreferencesJson::parse(file, bytes, decoded, language));
    TEST_ASSERT_EQUAL_STRING(foreign, language);
    TEST_ASSERT_EQUAL_UINT8(11, decoded.meter.trendSpan);
    TEST_ASSERT_TRUE(decoded.companionPower());
    TEST_ASSERT_TRUE(decoded.companionUpload());
    TEST_ASSERT_EQUAL_INT8(-14, decoded.utcOffsetQuarters);
    TEST_ASSERT_EQUAL_UINT32(0x654321 + ScopeAppearance::Roles - 1, decoded.scope.appearance.roles[ScopeAppearance::Roles - 1].rgb());
}

// The DMM trend's 3, 6, 12 and 24 h windows (bve#516): written as 1 h in trend_span_s, the only values builds
// before them read, and exactly in meter.trend_span_long_s, which they ignore. That key counts only beside
// 1 h and only with a 3..24 h window; anything else keeps trend_span_s.
void test_long_trend_windows_round_trip() {
    static char json[PreferencesJson::MaxBytes + 1];
    const long seconds[] = {10, 30, 60, 120, 300, 600, 1800, 3600, 10800, 21600, 43200, 86400};
    const auto number = [](const char *key) {
        const char *at = std::strstr(json, key);
        return at ? std::strtol(std::strchr(at, ':') + 1, nullptr, 10) : -1L;
    };
    for (uint8_t span = 0; span < 12; ++span) {
        Preferences values, decoded;
        values.meter.trendSpan = span;
        TEST_ASSERT_TRUE(values.valid());
        const size_t bytes = PreferencesJson::encode(values, json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_EQUAL_INT(span < 8 ? seconds[span] : 3600, number("\"trend_span_s\""));
        TEST_ASSERT_EQUAL_INT(span < 8 ? -1 : seconds[span], number("\"trend_span_long_s\""));
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL_UINT8(span, decoded.meter.trendSpan);
    }
    struct File { const char *json; uint8_t span; };
    for (const File file : {File{R"({"schema":1,"multimeter":{"trend_span_s":3600,"trend_span_long_s":86400}})", 11},
                            File{R"({"schema":1,"multimeter":{"trend_span_s":3600,"trend_span_long_s":10800}})", 8},
                            File{R"({"schema":1,"multimeter":{"trend_span_s":600,"trend_span_long_s":86400}})", 5},
                            File{R"({"schema":1,"multimeter":{"trend_span_s":3600,"trend_span_long_s":999}})", 7},
                            File{R"({"schema":1,"multimeter":{"trend_span_s":3600,"trend_span_long_s":1800}})", 7},
                            File{R"({"schema":1,"multimeter":{"trend_span_s":3600,"trend_span_long_s":"86400"}})", 7}}) {
        Preferences decoded;
        TEST_ASSERT_TRUE_MESSAGE(PreferencesJson::parse(file.json, std::strlen(file.json), decoded), file.json);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(file.span, decoded.meter.trendSpan, file.json);
    }
}

// GitHub #395, #418: Settings > Display > Adjustment pop-ups, right after Swap CH1/CH2: Off, DMM, Scope or
// Both, Off by default. Off leaves both keys out (older builds never see them); Both writes the Scope's key
// as older builds did, which they read as both screens; a file without the DMM's key keeps that meaning.
// A non-boolean value refuses the file; a missing one keeps Off and every other key of the file.
void test_adjustment_popups_setting_round_trip() {
    using Page = ui::SettingsPage;
    using Action = ui::SettingsAction;
    ui::SettingsMenu settings;
    settings.open(Page::Display, Action::AdjustmentPopups);
    const auto row = settings.selected();
    TEST_ASSERT_EQUAL(int(Action::AdjustmentPopups), int(settings.entry(row).action));
    TEST_ASSERT_EQUAL(int(Action::SwapChannels), int(settings.entry(row - 1).action));
    TEST_ASSERT_EQUAL(int(TextId::SettingsAdjustmentPopups), int(settings.entry(row).name));

    Preferences initial, decoded;
    TEST_ASSERT_FALSE(initial.scopeAdjustmentPopups);
    TEST_ASSERT_FALSE(initial.meterAdjustmentPopups);
    initial.swapChannels = 1;
    ui::SettingsProperties rows(settings, initial, initial.scope.runMode);
    TEST_ASSERT_EQUAL(int(ui::PropertyKind::Choice), int(rows.kind(row)));
    TEST_ASSERT_EQUAL_UINT(4, rows.options(row));
    TEST_ASSERT_EQUAL_UINT(0, rows.option(row));
    const char *names[] = {"Off", "DMM", "Scope", "Both"};
    char name[24];
    for (unsigned option = 0; option < 4; ++option) {
        rows.optionName(row, option, name, sizeof name);
        TEST_ASSERT_EQUAL_STRING(names[option], name);
    }
    struct Case { unsigned option; bool scope, meter, scopeKey, meterKey; };
    static char json[PreferencesJson::MaxBytes + 1];
    for (const Case c : {Case{1, false, true, false, true}, Case{2, true, false, true, true}, Case{3, true, true, true, true},
                         Case{0, false, false, false, false}}) {
        TEST_ASSERT_TRUE(rows.choose(row, c.option));
        TEST_ASSERT_EQUAL_UINT(c.option, rows.option(row));
        TEST_ASSERT_EQUAL(c.scope, rows.preferences().scopeAdjustmentPopups);
        TEST_ASSERT_EQUAL(c.meter, rows.preferences().meterAdjustmentPopups);
        rows.value(row, name, sizeof name);
        TEST_ASSERT_EQUAL_STRING(names[c.option], name);
        const size_t bytes = PreferencesJson::encode(rows.preferences(), json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_EQUAL(c.scopeKey, std::strstr(json, "\"scope_adjustment_popups\"") != nullptr);
        TEST_ASSERT_EQUAL(c.meterKey, std::strstr(json, "\"dmm_adjustment_popups\"") != nullptr);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL(c.scope, decoded.scopeAdjustmentPopups);
        TEST_ASSERT_EQUAL(c.meter, decoded.meterAdjustmentPopups);
        TEST_ASSERT_EQUAL_UINT(1, decoded.swapChannels); // The neighbouring setting stays as it was.
    }
    const char on[] = R"({"schema":1,"display":{"brightness":41,"scope_adjustment_popups":true}})"; // Older On: both.
    TEST_ASSERT_TRUE(PreferencesJson::parse(on, sizeof on - 1, decoded));
    TEST_ASSERT_TRUE(decoded.scopeAdjustmentPopups);
    TEST_ASSERT_TRUE(decoded.meterAdjustmentPopups);
    TEST_ASSERT_EQUAL_UINT(41, decoded.brightness);
    const char off[] = R"({"schema":1,"display":{"brightness":41,"scope_adjustment_popups":false}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(off, sizeof off - 1, decoded));
    TEST_ASSERT_FALSE(decoded.scopeAdjustmentPopups);
    TEST_ASSERT_FALSE(decoded.meterAdjustmentPopups);
    const char older[] = R"({"schema":1,"display":{"brightness":41}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(older, sizeof older - 1, decoded));
    TEST_ASSERT_FALSE(decoded.scopeAdjustmentPopups);
    TEST_ASSERT_FALSE(decoded.meterAdjustmentPopups);
    const char meter[] = R"({"schema":1,"display":{"brightness":41,"dmm_adjustment_popups":true}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(meter, sizeof meter - 1, decoded));
    TEST_ASSERT_FALSE(decoded.scopeAdjustmentPopups);
    TEST_ASSERT_TRUE(decoded.meterAdjustmentPopups);
    const char numeric[] = R"({"schema":1,"display":{"brightness":41,"scope_adjustment_popups":1}})";
    TEST_ASSERT_FALSE(PreferencesJson::parse(numeric, sizeof numeric - 1, decoded));
    const char meterNumeric[] = R"({"schema":1,"display":{"brightness":41,"dmm_adjustment_popups":1}})";
    TEST_ASSERT_FALSE(PreferencesJson::parse(meterNumeric, sizeof meterNumeric - 1, decoded));
}

void test_scope_keep_zoom_setting_round_trip() {
    using Page = ui::SettingsPage;
    using Action = ui::SettingsAction;
    ui::SettingsMenu settings;
    settings.open(Page::ScopeKeys, Action::KeepScopeZoom);
    const auto row = settings.selected();
    TEST_ASSERT_EQUAL(int(Action::KeepScopeZoom), int(settings.entry(row).action));

    Preferences initial, decoded;
    initial.scope.keys.automatic = ScopeKeys::Auto::Classic;
    ui::SettingsProperties rows(settings, initial, initial.scope.runMode);
    TEST_ASSERT_EQUAL(int(ui::PropertyKind::Toggle), int(rows.kind(row)));
    TEST_ASSERT_EQUAL_UINT(0, rows.option(row));
    static char json[PreferencesJson::MaxBytes + 1];
    for (unsigned option : {1u, 0u}) {
        TEST_ASSERT_TRUE(rows.choose(row, option));
        const size_t bytes = PreferencesJson::encode(rows.preferences(), json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_EQUAL(option != 0, std::strstr(json, "\"keep_zoom\"") != nullptr);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL(option != 0, decoded.scope.keys.keepZoom);
        TEST_ASSERT_EQUAL(int(ScopeKeys::Auto::Classic), int(decoded.scope.keys.automatic));
    }
}

// Issue #317: Settings > Display > Scope shortcuts > Invert scale keys, after Keep zoom and before Back.
// Off by default and absent from the file while off (older builds never see the key); a malformed or
// missing value keeps Off and every other key of the file.
void test_scope_invert_scale_keys_setting_round_trip() {
    using Page = ui::SettingsPage;
    using Action = ui::SettingsAction;
    ui::SettingsMenu settings;
    settings.open(Page::ScopeKeys, Action::InvertScaleKeys);
    const auto row = settings.selected();
    TEST_ASSERT_EQUAL(int(Action::InvertScaleKeys), int(settings.entry(row).action));
    TEST_ASSERT_TRUE(row > 0);
    TEST_ASSERT_EQUAL(int(Action::KeepScopeZoom), int(settings.entry(row - 1).action));
    TEST_ASSERT_EQUAL(int(Action::Back), int(settings.entry(row + 1).action));

    Preferences initial, decoded;
    TEST_ASSERT_FALSE(initial.scope.keys.invertScale);
    initial.scope.keys.automatic = ScopeKeys::Auto::Classic;
    initial.scope.keys.keepZoom = true;
    ui::SettingsProperties rows(settings, initial, initial.scope.runMode);
    TEST_ASSERT_EQUAL(int(ui::PropertyKind::Toggle), int(rows.kind(row)));
    TEST_ASSERT_EQUAL_UINT(2, rows.options(row));
    TEST_ASSERT_EQUAL_UINT(0, rows.option(row));
    static char json[PreferencesJson::MaxBytes + 1];
    for (unsigned option : {1u, 0u}) {
        TEST_ASSERT_TRUE(rows.choose(row, option));
        TEST_ASSERT_EQUAL(option != 0, rows.preferences().scope.keys.invertScale);
        TEST_ASSERT_EQUAL_UINT(option, rows.option(row));
        const size_t bytes = PreferencesJson::encode(rows.preferences(), json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_EQUAL(option != 0, std::strstr(json, "\"invert_scale\"") != nullptr);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL(option != 0, decoded.scope.keys.invertScale);
        TEST_ASSERT_TRUE(decoded.scope.keys.keepZoom); // The neighbouring keys stay as they were.
        TEST_ASSERT_EQUAL(int(ScopeKeys::Auto::Classic), int(decoded.scope.keys.automatic));
        TEST_ASSERT_TRUE(decoded.scope.keys == rows.preferences().scope.keys);
    }
    // ScopeKeys::operator== sees the new field (the settings flow compares before saving).
    ScopeKeys a, b;
    b.invertScale = true;
    TEST_ASSERT_FALSE(a == b);

    // A file from before #317 (no key) and malformed values: Off, and the rest of the file loads.
    const char *values[] = {nullptr, "\"yes\"", "1", "null", "{}", "[true]"};
    for (const char *value : values) {
        const int bytes = value
            ? std::snprintf(json, sizeof json,
                  "{\"schema\":1,\"display\":{\"brightness\":41},\"scope\":{\"keys\":{\"auto\":\"classic\","
                  "\"f2_hold\":\"reset_zoom_pan\",\"keep_zoom\":true,\"invert_scale\":%s}}}", value)
            : std::snprintf(json, sizeof json,
                  "{\"schema\":1,\"display\":{\"brightness\":41},\"scope\":{\"keys\":{\"auto\":\"classic\","
                  "\"f2_hold\":\"reset_zoom_pan\",\"keep_zoom\":true}}}");
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, size_t(bytes), decoded));
        TEST_ASSERT_FALSE(decoded.scope.keys.invertScale);
        TEST_ASSERT_TRUE(decoded.scope.keys.keepZoom);
        TEST_ASSERT_EQUAL(int(ScopeKeys::Auto::Classic), int(decoded.scope.keys.automatic));
        TEST_ASSERT_EQUAL(int(ScopeKeys::Reset::ZoomPan), int(decoded.scope.keys.reset));
        TEST_ASSERT_EQUAL_UINT(41, decoded.brightness);
    }
    const char on[] = R"({"schema":1,"scope":{"keys":{"invert_scale":true}}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(on, sizeof on - 1, decoded));
    TEST_ASSERT_TRUE(decoded.scope.keys.invertScale);
    TEST_ASSERT_FALSE(decoded.scope.keys.keepZoom);
}

// Issue #348: Settings > Display > Scope shortcuts > AUTO vertical offset, right after AUTO key. Auto
// (centre each waveform) by default and absent from the file; Keep 0 V is saved as keep_offset true. A
// malformed or missing value keeps Auto and every other key of the file.
void test_scope_auto_offset_setting_round_trip() {
    using Page = ui::SettingsPage;
    using Action = ui::SettingsAction;
    ui::SettingsMenu settings;
    settings.open(Page::ScopeKeys, Action::AutoOffset);
    const auto row = settings.selected();
    TEST_ASSERT_EQUAL(int(Action::AutoOffset), int(settings.entry(row).action));
    TEST_ASSERT_EQUAL(int(TextId::SettingsAutoOffset), int(settings.entry(row).name));
    TEST_ASSERT_TRUE(row > 0);
    TEST_ASSERT_EQUAL(int(Action::AutoKey), int(settings.entry(row - 1).action));
    TEST_ASSERT_EQUAL(int(Action::ResetHold), int(settings.entry(row + 1).action));

    Preferences initial, decoded;
    TEST_ASSERT_FALSE(initial.scope.keys.keepOffset);
    initial.scope.keys.automatic = ScopeKeys::Auto::Classic;
    initial.scope.keys.invertScale = true;
    ui::SettingsProperties rows(settings, initial, initial.scope.runMode);
    TEST_ASSERT_EQUAL(int(ui::PropertyKind::Choice), int(rows.kind(row)));
    TEST_ASSERT_EQUAL_UINT(2, rows.options(row));
    TEST_ASSERT_EQUAL_UINT(0, rows.option(row));
    char name[32];
    rows.optionName(row, 0, name, sizeof name);
    TEST_ASSERT_EQUAL_STRING("Auto", name);
    rows.optionName(row, 1, name, sizeof name);
    TEST_ASSERT_EQUAL_STRING("Keep 0 V", name);
    TEST_ASSERT_FALSE(rows.choose(row, 2));
    static char json[PreferencesJson::MaxBytes + 1];
    for (unsigned option : {1u, 0u}) {
        TEST_ASSERT_TRUE(rows.choose(row, option));
        TEST_ASSERT_EQUAL(option != 0, rows.preferences().scope.keys.keepOffset);
        TEST_ASSERT_EQUAL_UINT(option, rows.option(row));
        const size_t bytes = PreferencesJson::encode(rows.preferences(), json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_EQUAL(option != 0, std::strstr(json, "\"keep_offset\"") != nullptr);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL(option != 0, decoded.scope.keys.keepOffset);
        TEST_ASSERT_TRUE(decoded.scope.keys.invertScale); // The neighbouring keys stay as they were.
        TEST_ASSERT_EQUAL(int(ScopeKeys::Auto::Classic), int(decoded.scope.keys.automatic));
        TEST_ASSERT_TRUE(decoded.scope.keys == rows.preferences().scope.keys);
    }
    // ScopeKeys::operator== sees the new field (the settings flow compares before saving).
    ScopeKeys a, b;
    b.keepOffset = true;
    TEST_ASSERT_FALSE(a == b);

    // A file from before #348 (no key) and malformed values: Auto, and the rest of the file loads.
    const char *values[] = {nullptr, "false", "\"keep\"", "1", "null", "{}", "[true]"};
    for (const char *value : values) {
        const int bytes = value
            ? std::snprintf(json, sizeof json,
                  "{\"schema\":1,\"display\":{\"brightness\":41},\"scope\":{\"keys\":{\"auto\":\"classic\","
                  "\"keep_zoom\":true,\"keep_offset\":%s}}}", value)
            : std::snprintf(json, sizeof json,
                  "{\"schema\":1,\"display\":{\"brightness\":41},\"scope\":{\"keys\":{\"auto\":\"classic\",\"keep_zoom\":true}}}");
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, size_t(bytes), decoded));
        TEST_ASSERT_FALSE(decoded.scope.keys.keepOffset);
        TEST_ASSERT_TRUE(decoded.scope.keys.keepZoom);
        TEST_ASSERT_EQUAL(int(ScopeKeys::Auto::Classic), int(decoded.scope.keys.automatic));
        TEST_ASSERT_EQUAL_UINT(41, decoded.brightness);
    }
    const char on[] = R"({"schema":1,"scope":{"keys":{"keep_offset":true}}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(on, sizeof on - 1, decoded));
    TEST_ASSERT_TRUE(decoded.scope.keys.keepOffset);
    TEST_ASSERT_FALSE(decoded.scope.keys.keepZoom);
    TEST_ASSERT_EQUAL(int(ScopeKeys::Auto::Quick), int(decoded.scope.keys.automatic));
}

// Issue #362: Settings > Device > Power > 1 kHz reference, after Generator at startup. On by default; the
// toggle changes only the automatic reference square, never the manual generator settings, and is saved.
void test_power_generator_reference_setting_round_trip() {
    using Page = ui::SettingsPage;
    using Action = ui::SettingsAction;
    ui::SettingsMenu settings;
    settings.open(Page::Power, Action::GeneratorReference);
    const auto row = settings.selected();
    TEST_ASSERT_EQUAL(int(Action::GeneratorReference), int(settings.entry(row).action));
    TEST_ASSERT_TRUE(row > 0);
    TEST_ASSERT_EQUAL(int(Action::GeneratorStartup), int(settings.entry(row - 1).action));
    TEST_ASSERT_EQUAL(int(TextId::SettingsGeneratorReference), int(settings.entry(row).name));

    Preferences initial, decoded;
    TEST_ASSERT_TRUE(initial.generatorReference != 0);
    initial.generatorStartup = 1;
    initial.generatorLastOutput = 1;
    ui::SettingsProperties rows(settings, initial, initial.scope.runMode);
    TEST_ASSERT_EQUAL(int(ui::PropertyKind::Toggle), int(rows.kind(row)));
    TEST_ASSERT_EQUAL_UINT(2, rows.options(row));
    TEST_ASSERT_EQUAL_UINT(1, rows.option(row));
    static char json[PreferencesJson::MaxBytes + 1];
    for (unsigned option : {0u, 1u}) {
        TEST_ASSERT_TRUE(rows.choose(row, option));
        TEST_ASSERT_EQUAL(option != 0, rows.preferences().generatorReference != 0);
        TEST_ASSERT_EQUAL_UINT(option, rows.option(row));
        TEST_ASSERT_EQUAL_UINT(1, rows.preferences().generatorStartup); // The manual generator's settings stay.
        TEST_ASSERT_EQUAL_UINT(1, rows.preferences().generatorLastOutput);
        const size_t bytes = PreferencesJson::encode(rows.preferences(), json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL(option != 0, decoded.generatorReference != 0);
        TEST_ASSERT_EQUAL_UINT(1, decoded.generatorStartup);
    }
    TEST_ASSERT_FALSE(rows.choose(row, 2));
}

void test_thermocouple_settings_keep_the_selected_curve() {
    using dmm::ThermocoupleType;
    Preferences settings, decoded;
    settings.meter.temperature = {-450, true, dmm::JunctionSource::Manual};
    static char json[PreferencesJson::MaxBytes + 1];
    for (unsigned type = 0; type < unsigned(ThermocoupleType::Count); ++type) {
        settings.meter.temperature.type = ThermocoupleType(type);
        const size_t bytes = PreferencesJson::encode(settings, json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        const char *temperature = std::strstr(json, "\"temperature\":");
        TEST_ASSERT_NOT_NULL(temperature);
        TEST_ASSERT_EQUAL(type != unsigned(ThermocoupleType::K), std::strstr(temperature, "\"type\"") != nullptr);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_TRUE(decoded.meter.temperature == settings.meter.temperature);
    }
    const char upper[] = R"({"schema":1,"multimeter":{"temperature":{"junction_deci_c":250,"type":"B"}}})";
    TEST_ASSERT_TRUE(PreferencesJson::parse(upper, sizeof upper - 1, decoded));
    TEST_ASSERT_TRUE(decoded.meter.temperature.configured());
    TEST_ASSERT_EQUAL_UINT8(unsigned(ThermocoupleType::B), unsigned(decoded.meter.temperature.type));
    for (const char *type : {"\"unknown\"", "\"b\\u0000x\"", "null", "3"}) {
        const int bytes = std::snprintf(json, sizeof json,
            "{\"schema\":1,\"display\":{\"brightness\":41},\"multimeter\":{\"temperature\":"
            "{\"junction_deci_c\":250,\"fahrenheit\":true,\"source\":\"live\",\"type\":%s}}}", type);
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_EQUAL_UINT(41, decoded.brightness);
        TEST_ASSERT_TRUE(decoded.meter.temperature.fahrenheit);
        TEST_ASSERT_FALSE(decoded.meter.temperature.configured());
    }
}

void test_voltage_warning_settings_round_trip() {
    static char json[PreferencesJson::MaxBytes + 1];
    Preferences settings, decoded;
    // The defaults (GitHub #327: on, 60 V DC, 30 V AC, the sign only: the reading keeps its colour) are
    // not written: older builds never see the key.
    constexpr uint8_t Own = ColorValue::Inherit;
    TEST_ASSERT_TRUE(settings.meter.voltageWarning == dmm::VoltageWarning{});
    TEST_ASSERT_EQUAL_UINT8(Own, settings.meter.voltageWarningColor);
    size_t bytes = PreferencesJson::encode(settings, json, sizeof json);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    TEST_ASSERT_NULL(std::strstr(json, "\"voltage_warning\""));
    const struct { bool enabled; uint8_t dc, ac, color; } cases[] = {
        {false, 120, 50, ColorCatalog::Amber},
        {true, dmm::VoltageWarning::MinVolts, dmm::VoltageWarning::MaxVolts, Own},
        {true, 60, 30, ColorCatalog::Red}, // Only the colour differs: still written.
    };
    for (const auto &c : cases) {
        settings.meter.voltageWarning = {c.enabled, c.dc, c.ac};
        settings.meter.voltageWarningColor = c.color;
        TEST_ASSERT_TRUE(settings.valid());
        bytes = PreferencesJson::encode(settings, json, sizeof json);
        TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
        TEST_ASSERT_NOT_NULL(std::strstr(json, "\"voltage_warning\""));
        TEST_ASSERT_TRUE(PreferencesJson::parse(json, bytes, decoded));
        TEST_ASSERT_TRUE(decoded.meter.voltageWarning == settings.meter.voltageWarning);
        TEST_ASSERT_EQUAL_UINT8(c.color, decoded.meter.voltageWarningColor);
    }
    // A file from before #327 and malformed values: each element keeps its default alone, and the rest
    // of the file loads (an out-of-range threshold, a custom RGB the setting cannot hold, a wrong type).
    const struct { const char *value; bool enabled; uint8_t dc, ac, color; } files[] = {
        {nullptr, true, 60, 30, Own},
        {"[false,100,40,\"blue\"]", false, 100, 40, ColorCatalog::Blue},
        {"[false,9,251,\"#112233\"]", false, 60, 30, Own},
        {"[1,\"70\",33,\"red\"]", true, 60, 33, ColorCatalog::Red},
        {"[true,60,30,\"default\"]", true, 60, 30, Own},
        {"[true,60,30,\"pink\"]", true, 60, 30, Own}, // An unknown name keeps the default.
        {"[false]", false, 60, 30, Own},
        {"{\"enabled\":false}", true, 60, 30, Own},
        {"true", true, 60, 30, Own},
        {"null", true, 60, 30, Own},
    };
    for (const auto &f : files) {
        const int length = f.value
            ? std::snprintf(json, sizeof json, "{\"schema\":1,\"display\":{\"brightness\":41},\"multimeter\":{\"bar_scale_unit\":false,"
                                               "\"voltage_warning\":%s}}", f.value)
            : std::snprintf(json, sizeof json, "{\"schema\":1,\"display\":{\"brightness\":41},\"multimeter\":{\"bar_scale_unit\":false}}");
        TEST_ASSERT_TRUE_MESSAGE(PreferencesJson::parse(json, size_t(length), decoded), f.value ? f.value : "absent");
        TEST_ASSERT_EQUAL_UINT(41, decoded.brightness);
        TEST_ASSERT_FALSE(decoded.meter.barUnit);
        TEST_ASSERT_EQUAL_MESSAGE(f.enabled, decoded.meter.voltageWarning.enabled, f.value ? f.value : "absent");
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(f.dc, decoded.meter.voltageWarning.dcVolts, f.value ? f.value : "absent");
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(f.ac, decoded.meter.voltageWarning.acVolts, f.value ? f.value : "absent");
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(f.color, decoded.meter.voltageWarningColor, f.value ? f.value : "absent");
    }
}

int main() {
    lv_init();
    display = lv_display_create(320, 240);
    static uint16_t buffer[320 * 40];
    lv_display_set_buffers(display, buffer, nullptr, sizeof buffer, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x0b1120), 0);
    menu = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(menu);
    lv_obj_set_pos(menu, 8, 22);
    lv_obj_set_size(menu, 304, 182);
    const auto palette = fixturePalette(); // As ApplicationView::menuFrame styles the menu box.
    lv_obj_set_style_bg_color(menu, lv_color_hex(palette.surface), 0);
    lv_obj_set_style_bg_opa(menu, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(menu, lv_color_hex(palette.frame), 0);
    lv_obj_set_style_text_color(menu, lv_color_hex(palette.text), 0);
    lv_obj_set_style_border_width(menu, 1, 0);
    lv_obj_set_scrollable(menu, false);
    UNITY_BEGIN();
    RUN_TEST(test_short_settings_path_uses_ascii_ellipsis);
    RUN_TEST(test_memory_page_accounting);
    RUN_TEST(test_every_settings_page_in_every_language);
    RUN_TEST(test_dmm_function_memory_setting_round_trip);
    RUN_TEST(test_companion_power_round_trip);
    RUN_TEST(test_companion_upload_round_trip);
    RUN_TEST(test_time_zone_round_trip);
    RUN_TEST(test_a_settings_file_of_upstream_s_size_is_read);
    RUN_TEST(test_settings_file_is_saved_as_before);
    RUN_TEST(test_the_longest_settings_file_is_saved_and_read);
    RUN_TEST(test_long_trend_windows_round_trip);
    RUN_TEST(test_adjustment_popups_setting_round_trip);
    RUN_TEST(test_scope_keep_zoom_setting_round_trip);
    RUN_TEST(test_scope_invert_scale_keys_setting_round_trip);
    RUN_TEST(test_scope_auto_offset_setting_round_trip);
    RUN_TEST(test_power_generator_reference_setting_round_trip);
    RUN_TEST(test_thermocouple_settings_keep_the_selected_curve);
    RUN_TEST(test_voltage_warning_settings_round_trip);
    return UNITY_END();
}
