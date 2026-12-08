#pragma once
#include "lvgl.h"
#include <cstddef>
#include <cstdint>

namespace openosc::ui {
// A QR code drawn as one object (the fork's "Connect phone" page): the modules come from the QR
// generator LVGL vendors (qr_generator.c) and are painted as runs of rectangles, so no canvas or image
// buffer is needed. The object lives in the menu box and goes with it.
class QrCode {
public:
    static constexpr int MaxVersion = 7; // 45 modules: 154 bytes at the lowest error correction.
    static constexpr int Quiet = 4;      // Light modules around the code, as ISO/IEC 18004 asks (the object is white itself).
    static constexpr size_t Bytes = ((MaxVersion * 4 + 17) * (MaxVersion * 4 + 17) + 7) / 8 + 1;
    // The code for `text`; false (and no code) when it is empty or too long.
    bool encode(const char *text);
    int modules() const { return size_; }
    bool dark(int x, int y) const;
    // A square of `side` pixels: white, with the code centred at a whole number of pixels a module.
    lv_obj_t *create(lv_obj_t *parent, int x, int y, int side);
    // "WIFI:T:WPA;S:<ssid>;P:<password>;;" as phones' cameras read it (T:nopass without a password),
    // with the reserved characters escaped. Returns the length, 0 when `out` is too small.
    static size_t wifi(char *out, size_t capacity, const char *ssid, const char *password);
    // The buffer of wifi()'s longest text for names of `ssid` and `password` bytes: every character escaped.
    static constexpr size_t wifiBytes(size_t ssid, size_t password) {
        return sizeof "WIFI:T:WPA;S:" - 1 + 2 * ssid + sizeof ";P:" - 1 + 2 * password + sizeof ";;";
    }

private:
    static void draw(lv_event_t *event);
    lv_obj_t *object_ = nullptr;
    uint8_t code_[Bytes]{};
    int size_ = 0;
};
} // namespace openosc::ui
