#pragma once
#include "lvgl.h"
#include "openosc/ui/components/menu_palette.hpp"
#include "openosc/ui/editors/keyboard.hpp"

namespace openosc::ui {
// Draws a Keyboard's keys as one object (no object per key: the LVGL heap is small). The object lives
// in the menu box and goes with it; update() repaints it for the model's state.
class KeyboardView {
public:
    static constexpr int KeyWidth = 27, KeyHeight = 22, Gap = 2;
    static constexpr int Width = Keyboard::Columns * KeyWidth + (Keyboard::Columns - 1) * Gap;
    static constexpr int Height = Keyboard::Rows * KeyHeight + (Keyboard::Rows - 1) * Gap;
    lv_obj_t *create(lv_obj_t *parent, int x, int y);
    void update(const Keyboard &keys, const MenuPalette &palette);

private:
    static void draw(lv_event_t *event);
    lv_obj_t *object_ = nullptr;
    MenuPalette palette_{};
    unsigned selected_ = 0;
    char labels_[Keyboard::Keys][3]{}; // Kept for the draw tasks, which may run after draw() returns.
};
} // namespace openosc::ui
