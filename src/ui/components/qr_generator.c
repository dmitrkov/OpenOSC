// Nayuki's QR Code generator as LVGL vendors it (vendor/lvgl/src/libs/qrcode, MIT). lv_conf.h leaves
// LVGL's own QR widget off, which also empties the generator's source, so it is built here: the fork's
// "Connect phone" page (ui::QrCode) draws the modules itself, without LVGL's canvas.
#include "lvgl.h"
#undef LV_USE_QRCODE
#define LV_USE_QRCODE 1
#include "../../../vendor/lvgl/src/libs/qrcode/qrcodegen.c"
