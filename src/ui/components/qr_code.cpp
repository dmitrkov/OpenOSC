#include "openosc/ui/components/qr_code.hpp"
#include <cstring>

extern "C" {
#include "src/libs/qrcode/qrcodegen.h"
}

namespace openosc::ui {
static_assert(QrCode::Bytes == qrcodegen_BUFFER_LEN_FOR_VERSION(QrCode::MaxVersion), "The buffer of the largest version");

bool QrCode::encode(const char *text) {
    size_ = 0;
    if (!text || !*text) return false;
    uint8_t scratch[Bytes];
    if (!qrcodegen_encodeText(text, scratch, code_, qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN, MaxVersion,
                              qrcodegen_Mask_AUTO, true)) return false;
    size_ = qrcodegen_getSize(code_);
    return true;
}
bool QrCode::dark(int x, int y) const { return size_ && qrcodegen_getModule(code_, x, y); }

size_t QrCode::wifi(char *out, size_t capacity, const char *ssid, const char *password) {
    size_t used = 0;
    bool fits = true;
    const auto put = [&](char c) { if (used + 1 < capacity) out[used++] = c; else fits = false; };
    const auto plain = [&](const char *text) { while (*text) put(*text++); };
    const auto escaped = [&](const char *text) {
        for (; *text; ++text) {
            if (std::strchr("\\;,:\"", *text)) put('\\');
            put(*text);
        }
    };
    const bool secured = password && *password;
    plain(secured ? "WIFI:T:WPA;S:" : "WIFI:T:nopass;S:");
    escaped(ssid ? ssid : "");
    if (secured) { plain(";P:"); escaped(password); }
    plain(";;");
    if (!capacity) return 0;
    out[fits ? used : 0] = '\0';
    return fits ? used : 0;
}

lv_obj_t *QrCode::create(lv_obj_t *parent, int x, int y, int side) {
    object_ = lv_obj_create(parent);
    lv_obj_remove_style_all(object_);
    lv_obj_set_pos(object_, x, y);
    lv_obj_set_size(object_, side, side);
    lv_obj_set_style_bg_color(object_, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(object_, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(object_, draw, LV_EVENT_DRAW_MAIN, this);
    lv_obj_add_event_cb(object_, [](lv_event_t *event) {
        static_cast<QrCode *>(lv_event_get_user_data(event))->object_ = nullptr;
    }, LV_EVENT_DELETE, this);
    return object_;
}
void QrCode::draw(lv_event_t *event) {
    const auto &code = *static_cast<QrCode *>(lv_event_get_user_data(event));
    if (!code.object_ || !code.size_) return;
    auto *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(code.object_, &area);
    const int side = lv_area_get_width(&area), scale = side / (code.size_ + 2 * Quiet);
    if (scale < 1) return;
    const int origin = (side - scale * code.size_) / 2;
    lv_draw_rect_dsc_t ink;
    lv_draw_rect_dsc_init(&ink);
    ink.bg_color = lv_color_black();
    ink.bg_opa = LV_OPA_COVER;
    for (int y = 0; y < code.size_; ++y)
        for (int x = 0; x < code.size_;) {
            if (!code.dark(x, y)) { ++x; continue; }
            const int start = x;
            while (x < code.size_ && code.dark(x, y)) ++x;
            const lv_area_t run = {lv_coord_t(area.x1 + origin + start * scale), lv_coord_t(area.y1 + origin + y * scale),
                                   lv_coord_t(area.x1 + origin + x * scale - 1), lv_coord_t(area.y1 + origin + (y + 1) * scale - 1)};
            lv_draw_rect(layer, &ink, &run);
        }
}
} // namespace openosc::ui
