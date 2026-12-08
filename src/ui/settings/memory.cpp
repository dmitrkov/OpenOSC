#include "openosc/ui/settings/view.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/fonts.hpp"
#include <cstdio>

namespace openosc::ui {
namespace {
// One table line each (IBM Plex 12 is 14 px high: neighbouring labels share a transparent pixel row).
constexpr int Top = 46, Pitch = 13, Height = 14;
constexpr int NameX = 12, NameWidth = 84, Left = 98, Width = 62, Gap = 2, LineWidth = 280;
constexpr int column(unsigned index) { return Left + int(index) * (Width + Gap); }
// Kibibytes with three decimals, rounded: "1023.969". A step is under 1 byte, so a nonzero amount never
// shows as 0.000 (32 free bytes are "0.031"); the floor keeps that true whatever the rounding.
struct Kib {
    struct Thousandths { uint32_t value; };
    char text[16];
    static uint32_t thousandths(uint32_t bytes) {
        const auto value = static_cast<uint32_t>((uint64_t(bytes) * 1000 + 512) / 1024);
        return bytes && !value ? 1 : value;
    }
    explicit Kib(Thousandths shown) {
        std::snprintf(text, sizeof text, "%lu.%03lu", static_cast<unsigned long>(shown.value / 1000),
                      static_cast<unsigned long>(shown.value % 1000));
    }
    explicit Kib(uint32_t bytes) : Kib(Thousandths{thousandths(bytes)}) {}
    operator const char *() const & { return text; }
    operator const char *() const && = delete;
};
// A two-argument template in each version the language gives, for TextFit; filled in place (the
// candidates point into its texts).
struct Formatted {
    char text[TextCandidates::Capacity][128];
    TextCandidates candidates;
    template <TextId Id>
    const TextCandidates &format(const char *first, const char *second) {
        auto &c = candidates;
        c = TextCandidates();
        c.id = Id;
        for (auto v : {i18n::Variant::Full, i18n::Variant::Short, i18n::Variant::Compact}) {
            i18n::format<Id>(text[c.count], sizeof text[c.count], v, first, second);
            c.add(text[c.count], v);
        }
        return c;
    }
};
} // namespace

void SettingsView::memory(const SettingsMenu &menu, const MemoryReport &report) {
    breadcrumb(menu);
    int y = Top;
    // Used, free and size right-aligned in their columns; a dash each without a value. The smaller of used
    // and free is rounded and the other is the rest of the size as shown, so the two add up to it.
    const auto numbers = [&](const uint32_t *bytes) {
        Kib::Thousandths shown[3] = {};
        if (bytes) {
            const unsigned smaller = bytes[0] < bytes[1] ? 0 : 1;
            shown[2].value = Kib::thousandths(bytes[2]);
            shown[smaller].value = Kib::thousandths(bytes[smaller]);
            shown[1 - smaller].value = shown[2].value - shown[smaller].value;
        }
        for (unsigned i = 0; i < 3; ++i) {
            const Kib value(shown[i]);
            auto *label = text(bytes ? static_cast<const char *>(value) : "-", column(i), y, Width, &openosc_mono_12, Height);
            lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
        }
    };
    const auto secondary = [&](lv_obj_t *label) { lv_obj_set_style_text_color(label, lv_color_hex(palette_.secondary), 0); };

    secondary(fitted(TextCandidates::of(TextId::MemoryStatic), NameX, y, NameWidth, Height, "Memory.static"));
    const TextId headings[] = {TextId::MemoryUsed, TextId::MemoryFree, TextId::MemorySize};
    for (unsigned i = 0; i < 3; ++i) {
        auto *label = fitted(TextCandidates::of(headings[i]), column(i), y, Width, Height, "Memory.heading");
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
        secondary(label);
    }
    const char *stack = nullptr;
    for (unsigned i = 0; i < report.count; ++i) {
        const auto &region = report.regions[i];
        if (region.stack) stack = region.name;
        y += Pitch;
        text(region.name, NameX, y, NameWidth, Elements::font(12), Height);
        const uint32_t values[] = {region.used, region.free(), region.size};
        numbers(values);
    }
    // The GUI heap: how much of its pool, part of heapBank's static use, is taken now.
    y += Pitch;
    fitted(TextCandidates::of(TextId::MemoryGuiHeap), NameX, y, NameWidth, Height, "Memory.heap");
    const auto &heap = report.heap;
    Formatted line; // The heap's details, then the note.
    if (!report.heapValid) numbers(nullptr);
    else {
        const uint32_t values[] = {heap.used, heap.free, heap.total};
        numbers(values);
        y += Pitch;
        const Kib peak(heap.peak), block(heap.largestFree);
        secondary(fitted(line.format<TextId::MemoryHeapDetail>(peak, block), NameX, y, LineWidth, Height, "Memory.detail"));
    }
    if (stack && report.heapBank) {
        y += Pitch;
        secondary(fitted(line.format<TextId::MemoryNote>(stack, report.heapBank), NameX, y, LineWidth, Height, "Memory.note"));
    }
}
} // namespace openosc::ui
