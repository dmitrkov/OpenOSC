// The menu's objects that a component keeps between two drawings (fork #48): the open list of a Choice row
// and the generator's draft preview. The menu deletes its children when it is cleaned or rebuilt, so each
// component forgets its objects then and creates them again in the next menu.
#include "openosc/ui/components/choice_popup.hpp"
#include "openosc/ui/components/generator_preview.hpp"
#include <cstdio>
#include <unity.h>

using namespace openosc;

namespace {
struct OneChoice final : ui::PropertyList {
    const char *title() const override { return ""; }
    unsigned count() const override { return 1; }
    ui::PropertyKind kind(unsigned) const override { return ui::PropertyKind::Choice; }
    unsigned options(unsigned) const override { return 3; }
    void optionName(unsigned, unsigned index, char *out, size_t size) const override { std::snprintf(out, size, "Option %u", index); }
};
lv_obj_t *menu() {
    auto *box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 304, 218);
    return box;
}
const OneChoice choices;
const ui::MenuPalette palette{};
// As in ApplicationView, they outlive every menu: an object deleted later still reaches them.
ui::ChoicePopup popup;
ui::GeneratorPreview preview;
} // namespace

void setUp() {}
void tearDown() { lv_obj_clean(lv_screen_active()); } // Every test starts with nothing built.

void test_choice_list_forgets_the_objects_its_menu_cleaned() {
    auto *box = menu();
    TEST_ASSERT_FALSE(popup.built());
    popup.show(box, 24, choices, 0, 0, palette);
    TEST_ASSERT_TRUE(popup.built());
    TEST_ASSERT_EQUAL(1, lv_obj_get_child_count(box));
    lv_obj_clean(box); // As ApplicationView::menuFrame does for a new page.
    TEST_ASSERT_FALSE(popup.built());
}
void test_choice_list_is_created_again_in_the_next_menu() {
    auto *first = menu();
    popup.show(first, 24, choices, 0, 0, palette);
    lv_obj_delete(first); // As ApplicationView::build does for a new theme or language.
    TEST_ASSERT_FALSE(popup.built());
    auto *second = menu();
    popup.show(second, 24, choices, 0, 1, palette);
    TEST_ASSERT_TRUE(popup.built());
    TEST_ASSERT_EQUAL(1, lv_obj_get_child_count(second));
    popup.hide();
    TEST_ASSERT_TRUE(lv_obj_is_hidden(lv_obj_get_child(second, 0)));
}
// A list reset by hand and shown in another menu while its first box still exists: that box, deleted later,
// is not the list's any more.
void test_choice_list_keeps_the_newer_of_two_boxes() {
    auto *first = menu(), *second = menu();
    popup.show(first, 24, choices, 0, 0, palette);
    popup.reset();
    popup.show(second, 24, choices, 0, 0, palette);
    lv_obj_delete(first);
    TEST_ASSERT_TRUE(popup.built());
    lv_obj_delete(second);
    TEST_ASSERT_FALSE(popup.built());
}
void test_generator_preview_forgets_the_object_its_menu_cleaned() {
    auto *box = menu();
    TEST_ASSERT_NULL(preview.object());
    auto *created = preview.create(box);
    TEST_ASSERT_NOT_NULL(created);
    TEST_ASSERT_EQUAL_PTR(created, preview.object());
    lv_obj_clean(box);
    TEST_ASSERT_NULL(preview.object());
    preview.update(generator::Settings{}, 0x38bdf8); // No object to redraw: only its state changes.
    TEST_ASSERT_NULL(preview.object());
    created = preview.create(box);
    TEST_ASSERT_EQUAL_PTR(created, preview.object());
    TEST_ASSERT_EQUAL(1, lv_obj_get_child_count(box));
}
// An older object deleted after a newer one was created is not the preview's any more: the newer one stays.
void test_generator_preview_keeps_the_newer_of_two_objects() {
    auto *first = menu(), *second = menu();
    preview.create(first);
    auto *newer = preview.create(second);
    lv_obj_delete(first);
    TEST_ASSERT_EQUAL_PTR(newer, preview.object());
    lv_obj_delete(second);
    TEST_ASSERT_NULL(preview.object());
}
// The older of two objects, still on screen after the newer one went: it draws by its own coordinates.
void test_generator_preview_draws_an_object_that_is_not_its_last() {
    auto *first = menu(), *second = menu();
    auto *older = preview.create(first);
    lv_obj_set_size(older, 120, 60);
    preview.create(second);
    preview.update(generator::Settings{}, 0x38bdf8);
    lv_obj_delete(second);
    TEST_ASSERT_NULL(preview.object());
    lv_obj_invalidate(older);
    lv_refr_now(nullptr);
    TEST_ASSERT_EQUAL(1, lv_obj_get_child_count(first));
}

int main() {
    lv_init();
    auto *display = lv_display_create(320, 240);
    static uint16_t buffer[320 * 40];
    lv_display_set_buffers(display, buffer, nullptr, sizeof buffer, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *shown, const lv_area_t *, uint8_t *) { lv_display_flush_ready(shown); });
    UNITY_BEGIN();
    RUN_TEST(test_choice_list_forgets_the_objects_its_menu_cleaned);
    RUN_TEST(test_choice_list_is_created_again_in_the_next_menu);
    RUN_TEST(test_choice_list_keeps_the_newer_of_two_boxes);
    RUN_TEST(test_generator_preview_forgets_the_object_its_menu_cleaned);
    RUN_TEST(test_generator_preview_keeps_the_newer_of_two_objects);
    RUN_TEST(test_generator_preview_draws_an_object_that_is_not_its_last);
    return UNITY_END();
}
