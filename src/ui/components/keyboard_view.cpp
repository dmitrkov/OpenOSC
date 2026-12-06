#include "openosc/ui/components/keyboard_view.hpp"
#include "openosc/ui/components/elements.hpp"

namespace openosc::ui {
lv_obj_t *KeyboardView::create(lv_obj_t *parent, int x, int y) {
    object_ = lv_obj_create(parent);
    lv_obj_remove_style_all(object_);
    lv_obj_set_pos(object_, x, y);
    lv_obj_set_size(object_, Width, Height);
    lv_obj_add_event_cb(object_, draw, LV_EVENT_DRAW_MAIN, this);
    // The menu box is cleaned for its next page: the pointer must not outlive the object.
    lv_obj_add_event_cb(object_, [](lv_event_t *event) {
        static_cast<KeyboardView *>(lv_event_get_user_data(event))->object_ = nullptr;
    }, LV_EVENT_DELETE, this);
    return object_;
}
void KeyboardView::update(const Keyboard &keys, const MenuPalette &palette) {
    palette_ = palette;
    selected_ = keys.selected();
    for (unsigned i = 0; i < Keyboard::Keys; ++i) {
        const char c = keys.key(i);
        if (c == ' ') { labels_[i][0] = 's'; labels_[i][1] = 'p'; labels_[i][2] = '\0'; } // The space key.
        else { labels_[i][0] = c; labels_[i][1] = '\0'; }
    }
    if (object_) lv_obj_invalidate(object_);
}
void KeyboardView::draw(lv_event_t *event) {
    const auto &view = *static_cast<KeyboardView *>(lv_event_get_user_data(event));
    if (!view.object_) return;
    auto *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(view.object_, &area);
    const lv_font_t *font = Elements::font(14);
    const int line = lv_font_get_line_height(font);
    for (unsigned i = 0; i < Keyboard::Keys; ++i) {
        const bool selected = i == view.selected_;
        const int x = area.x1 + int(i % Keyboard::Columns) * (KeyWidth + Gap);
        const int y = area.y1 + int(i / Keyboard::Columns) * (KeyHeight + Gap);
        const lv_area_t key = {lv_coord_t(x), lv_coord_t(y), lv_coord_t(x + KeyWidth - 1), lv_coord_t(y + KeyHeight - 1)};
        lv_draw_rect_dsc_t box;
        lv_draw_rect_dsc_init(&box);
        box.bg_color = lv_color_hex(selected ? view.palette_.selection : view.palette_.surface);
        box.bg_opa = LV_OPA_COVER;
        box.border_color = lv_color_hex(selected ? view.palette_.accent : view.palette_.frame);
        box.border_width = 1;
        box.border_opa = LV_OPA_COVER;
        box.radius = 2;
        lv_draw_rect(layer, &box, &key);
        lv_draw_label_dsc_t label;
        lv_draw_label_dsc_init(&label);
        label.font = font;
        label.color = lv_color_hex(selected ? view.palette_.accent : view.palette_.text);
        label.text = view.labels_[i];
        label.align = LV_TEXT_ALIGN_CENTER;
        const int top = y + (KeyHeight - line) / 2;
        const lv_area_t text = {lv_coord_t(x), lv_coord_t(top), lv_coord_t(x + KeyWidth - 1), lv_coord_t(top + line - 1)};
        lv_draw_label(layer, &label, &text);
    }
}
} // namespace openosc::ui
