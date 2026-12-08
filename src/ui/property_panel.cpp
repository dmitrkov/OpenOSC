#include "openosc/ui/application_view.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/components/property_rows.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/components/menu_row.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/components/keyboard_view.hpp"
#include "openosc/ui/components/qr_code.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>

namespace openosc {
namespace {
// The Wi-Fi keyboard's and the Connect phone page's objects (fork #12), built at the first view build in the
// LVGL heap (AXI SRAM), at its start while it is empty, and kept: as members of ApplicationView, which lives on
// the main stack in DTCM, their 0.4 KiB came out of a stack that AUTO and a mode change on the Scope already
// overran (fork #43: a StackOverflow reset record). Not in .bss (DTCM, the stack's other end) nor a section of
// their own (AXI, SRAM4 are full). Kept, not freed with the page: LVGL's draw tasks may read the keyboard's
// labels after its object is gone, and a block freed amid others would split the heap GuiHeap::spare takes
// 4 KiB from.
ui::KeyboardView *keyboardObject = nullptr;
ui::QrCode *qrObject = nullptr;
template <class T> T *uiPage(T *&object) {
    if (!object)
        if (void *memory = lv_malloc(sizeof(T))) object = new (memory) T;
    return object;
}
} // namespace
void ApplicationView::reserveMenuPages() {
    uiPage(keyboardObject);
    uiPage(qrObject);
}
void ApplicationView::properties(const ui::PropertyList &properties, unsigned selected) {
    ui::PropertyNavigator browse;
    browse.reset(selected);
    this->properties(properties, browse);
}
void ApplicationView::properties(const ui::PropertyList &properties, const ui::PropertyNavigator &navigator) {
    menuFrame(properties.title(), true, true);
    // The panel's own card (its role, whatever its title says in the language in force), else F4
    // (Analyze) on the Scope and F3 (Params) on the generator.
    const int key = properties.softKey();
    if (mode_ == MeasurementMode::Oscilloscope) host_.parameters().select(key >= 0 ? unsigned(key) : 3);
    else if (mode_ == MeasurementMode::Generator) host_.parameters().select(key >= 0 ? unsigned(key) : 2);
    // The panel's notice over its rows: one line in IBM Plex 12, else the condensed 11, else up to three
    // lines (the rows move down and show one fewer). Never cut; one longer still is reported.
    int noticeHeight = 0;
    if (properties.notice()) {
        constexpr int Width = 282, Line = 16;
        auto *notice = menuContent_.text(menu_, "", 10, 29);
        const auto candidates = ui::TextCandidates::of(properties.notice());
        auto policy = ui::TextPolicy::faces(font(12), font(11));
        policy.wrap = policy.critical = true;
        auto choice = ui::TextFit::choose(candidates, policy, Width, Line);
        if (!choice.fits()) choice = ui::TextFit::choose(candidates, policy, Width, 3 * Line);
        ui::TextDiagnostics::report("Panel.notice", candidates, policy, choice, Width, 3 * Line);
        ui::TextFit::apply(notice, choice);
        noticeHeight = std::max(Line, std::min(3 * Line, choice.height));
        lv_obj_set_size(notice, Width, noticeHeight);
        lv_obj_set_style_text_color(notice,lv_color_hex(menuPalette_.secondary),0);
    }
    const unsigned visible = properties.preview() ? 3 : noticeHeight > 16 ? 3 : noticeHeight ? 4 : 5;
    const ui::PropertyRows rows{noticeHeight ? 34 + noticeHeight : 30, 26, 25, visible};
    char page[24];
    std::snprintf(page,sizeof page,"%u/%u",navigator.row()/visible+1,(properties.count()+visible-1)/visible);
    auto *counter = menuContent_.text(menu_, page, 252, 7);
    lv_obj_set_size(counter, 40, 16);
    lv_obj_set_style_text_align(counter, LV_TEXT_ALIGN_RIGHT, 0);
    rows.draw(menuContent_, menu_, properties, navigator, menuPalette_);
    if (const auto *draft=properties.preview()) {
        auto *object=draftPreview_.object();
        if (!object) object=draftPreview_.create(menu_);
        lv_obj_set_pos(object,10,130); lv_obj_set_size(object,284,36);
        lv_obj_set_hidden(object,false);
        unsigned points; uint32_t revision;
        const uint16_t *samples=properties.previewSamples(points,revision);
        draftPreview_.update(*draft,shown().generator,samples,points,revision);
    }
    choice(properties, navigator, 24);
}
void ApplicationView::choice(const ui::PropertyList &list, const ui::PropertyNavigator &navigator, int top) {
    if (navigator.mode() == ui::PropertyNavigator::Mode::Choice)
        choicePopup_.show(menu_, top, list, navigator.row(), navigator.draft(), menuPalette_);
    else choicePopup_.hide();
}
void ApplicationView::frequencyEditor(const ui::FrequencyEditor &editor) {
    menuFrame(editor.samples() ? TextId::SampleRateTitle : TextId::FrequencyTitle, true);
    host_.parameters().select(1);
    char number[24], step[32], text[64];
    editor.text(number, sizeof number);
    auto *value = label(menu_, number, 10, 34);
    lv_obj_set_size(value, 254, 44);
    lv_obj_set_style_text_font(value, font(32), 0);
    lv_obj_update_layout(value);
    lv_point_t position;
    lv_label_get_letter_pos(value, editor.digit(), &position);
    auto *marker = lv_obj_create(menu_);
    lv_obj_remove_style_all(marker);
    lv_obj_set_pos(marker, 9 + position.x, 33);
    lv_obj_set_size(marker, lv_font_get_glyph_width(font(32), number[editor.digit()], 0) + 2, 40);
    lv_obj_set_style_border_width(marker, 1, 0);
    lv_obj_set_style_border_color(marker, lv_color_hex(menuPalette_.accent), 0);
    auto *unit = label(menu_, editor.unit(), 234, 43);
    lv_obj_set_style_text_font(unit, font(24), 0);
    lv_obj_set_size(unit, 60, 32);
    lv_obj_set_style_text_align(unit, LV_TEXT_ALIGN_RIGHT, 0);
    plot::Format::quantity(editor.step() / 1000.0, editor.baseUnit(), step, sizeof step);
    ui::MenuRow(menu_, 87, 25, TextId::MsgUnit, editor.unit(), false, menuPalette_);
    ui::MenuRow(menu_, 113, 25, TextId::GainStep, step, true, menuPalette_);
    plot::Format::quantity(editor.value() / 1000.0, editor.baseUnit(), text, sizeof text);
    ui::MenuRow(menu_, 139, 25, TextId::FrequencyDraft, text, false, menuPalette_);
}
// The Wi-Fi password page: the network at the right of the title, the text typed so far in a frame and
// the keys (one object, KeyboardView); the soft keys say what F1-F4 do.
void ApplicationView::passwordKeyboard(const ui::Keyboard &keys, const char *network) {
    menuFrame(TextId::MsgWiFiPassword, true);
    // Right of the title as drawn (a translation may be long), at least half the row for the network.
    const int titleEnd = 10 + ui::TextFit::width(lv_label_get_text(lv_obj_get_child(menu_, 0)), font(14)) + 8;
    const int nameX = std::min(std::max(titleEnd, 150), 150 + 144 / 2);
    auto *name = label(menu_, network ? network : "", nameX, 4);
    lv_obj_set_size(name, 294 - nameX, 16);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(name, lv_color_hex(menuPalette_.secondary), 0);
    auto *frame = lv_obj_create(menu_);
    lv_obj_remove_style_all(frame);
    lv_obj_set_pos(frame, 8, 24);
    lv_obj_set_size(frame, ui::KeyboardView::Width, 22);
    lv_obj_set_style_border_width(frame, 1, 0);
    lv_obj_set_style_border_color(frame, lv_color_hex(menuPalette_.accent), 0);
    lv_obj_set_style_radius(frame, 2, 0);
    // The end of a long text stays in view: the last characters that fit, after two dots (ASCII: a
    // character a byte).
    constexpr int TextWidth = 236;
    const unsigned length = keys.length();
    const char *tail = keys.text();
    char typed[ui::Keyboard::Capacity + 3];
    if (ui::TextFit::width(tail, font(14)) > TextWidth) {
        const int room = TextWidth - ui::TextFit::width("..", font(14));
        while (*tail && ui::TextFit::width(tail, font(14)) > room) ++tail;
        std::snprintf(typed, sizeof typed, "..%s", tail);
    } else std::snprintf(typed, sizeof typed, "%s", tail);
    auto *text = label(menu_, typed, 14, 26);
    lv_obj_set_style_text_font(text, font(14), 0);
    lv_obj_set_size(text, TextWidth, 18);
    lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_CLIP);
    char count[12];
    std::snprintf(count, sizeof count, "%u/%u", length, ui::Keyboard::Capacity);
    auto *counter = label(menu_, count, 252, 27);
    lv_obj_set_size(counter, 40, 16);
    lv_obj_set_style_text_align(counter, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(counter, lv_color_hex(menuPalette_.secondary), 0);
    if (auto *keyboardView = uiPage(keyboardObject)) {
        keyboardView->create(menu_, 8, 49);
        keyboardView->update(keys, menuPalette_);
    }
}
// The "Connect phone" page: the code at the left, what it leads to at the right.
void ApplicationView::connectPhone(const char *code, const char *network, const char *password, const char *address) {
    menuFrame(TextId::ForkConnectPhone, true);
    constexpr int Side = 148, Top = 26, Left = 8, TextX = Left + Side + 8, TextWidth = 304 - TextX - 8;
    auto *qrCode = uiPage(qrObject);
    const bool coded = qrCode && qrCode->encode(code);
    if (coded) qrCode->create(menu_, Left, Top, Side);
    int y = Top;
    // More than the largest code holds (fork #48): the texts below still connect. Not said for a code that
    // has no object to draw it: too long would be untrue there.
    if (qrCode && !coded && code && *code) {
        auto *note = label(menu_, tr(TextId::ForkQrTooLong), Left, y);
        lv_obj_set_width(note, 288);
        lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(note, lv_color_hex(menuPalette_.secondary), 0);
        lv_obj_update_layout(note);
        y += std::max<int>(16, lv_obj_get_height(note)) + 6;
    }
    const auto pair = [&](TextId name, const char *value) {
        if (!value || !*value) return;
        auto *caption = label(menu_, tr(name), coded ? TextX : Left, y);
        lv_obj_set_size(caption, coded ? TextWidth : 288, 16);
        lv_label_set_long_mode(caption, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(caption, lv_color_hex(menuPalette_.secondary), 0);
        auto *text = label(menu_, value, coded ? TextX : Left, y + 16);
        lv_obj_set_width(text, coded ? TextWidth : 288);
        lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_update_layout(text);
        y += 16 + std::max<int>(16, lv_obj_get_height(text)) + 6;
    };
    pair(TextId::CompanionNetwork, network);
    pair(TextId::CompanionAddress, address);
    pair(TextId::CompanionApPassword, password); // Last: a long one wraps over the most lines.
    if (!coded && y == Top) label(menu_, tr(TextId::CompanionOffline), Left, Top);
}
} // namespace openosc
