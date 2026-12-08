#pragma once
#include "usbd_msc.h"

namespace openosc::usb {
// Whether Recovery's USB disk may be detached from the host now (UsbMassStorage::stop asks at every pass
// of its wait, with the USB interrupt masked).
// - A complete command and a quiet bus: at once, QuietMs after the last USB activity.
// - Else the wait goes on, for WaitMs at most. Then the disk is detached when nothing can be lost by it:
//   no host is configured (a pulled cable, a suspended bus), or the command already failed and the device
//   only waits for the host to clear a pipe and read the status (fork #66). A working host does that in
//   milliseconds; one that went silent there no longer keeps Recovery from its update, start or power off.
// - Otherwise the detach is refused: a command is under way that the host has not finished (a write
//   whose data is still to come).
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
        return configured && !failed(transport) ? Verdict::Refuse : Verdict::Detach;
    }

private:
    // The command failed: a write that halted Bulk-Out, a failed status on its way, or a command the
    // transport rejected (a read that failed inside its data too) and whose status the host has yet to ask for.
    static constexpr bool failed(const USBD_MSC_BOT_HandleTypeDef *transport) {
        return transport && (transport->bot_state == USBD_BOT_DATA_OUT_HALTED || transport->bot_state == USBD_BOT_FAILED_CSW ||
                             transport->bot_status == USBD_BOT_STATUS_ABORTED);
    }
};
} // namespace openosc::usb
