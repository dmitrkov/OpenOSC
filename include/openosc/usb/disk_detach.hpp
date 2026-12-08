#pragma once
#include "usbd_msc.h"

namespace openosc::usb {
// Whether Recovery's USB disk may be detached from the host now (UsbMassStorage::stop asks at every pass
// of its wait, with the USB interrupt masked).
// - A complete command and a quiet bus: at once, QuietMs after the last USB activity.
// - Else the wait goes on, for WaitMs at most. Then the disk is detached when no host is configured (a
//   pulled cable, a suspended bus), and refused when one is: a command is under way that the host has
//   not finished (a write whose data is still to come).
class DiskDetach {
public:
    enum class Verdict : uint8_t { Wait, Detach, Refuse };
    static constexpr uint32_t QuietMs = 20, WaitMs = 1000;
    // transport: the disk's Bulk-Only Transport, null when the class is not set up. configured: the device
    // state is USBD_STATE_CONFIGURED. quietMs: since the last USB activity. waitedMs: since the wait began.
    static constexpr Verdict verdict(const USBD_MSC_BOT_HandleTypeDef *transport, bool configured, uint32_t quietMs,
                                     uint32_t waitedMs) {
        const bool idle = !transport || transport->bot_state == USBD_BOT_IDLE;
        if (idle && quietMs >= QuietMs) return Verdict::Detach;
        if (waitedMs < WaitMs) return Verdict::Wait;
        return configured ? Verdict::Refuse : Verdict::Detach;
    }
};
} // namespace openosc::usb
