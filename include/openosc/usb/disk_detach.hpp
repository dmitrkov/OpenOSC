#pragma once
#include "usbd_msc.h"

namespace openosc::usb {
// Whether Recovery's USB disk may be detached from the host now (UsbMassStorage::stop asks at every pass
// of its wait, with the USB interrupt masked).
// - A complete command and a quiet bus: at once, QuietMs after the last USB activity.
// - A command that already failed, with the bus quiet for WaitMs since: at once (fork #66). The device
//   only waits there for the host to clear a pipe and read the status, so nothing can be lost; a working
//   host does that within milliseconds of the failure, and one that went silent no longer keeps Recovery
//   from its update, start or power off.
// - Else the wait goes on, for WaitMs at most. Then the disk is detached when no host is configured (a
//   pulled cable, a suspended bus), and refused when one is: a command is under way that the host has
//   not finished (a write whose data is still to come), or one failed too short a time ago.
// The bus is quiet since the last transfer on the disk's bulk pipes; the control pipe (a clear-halt, a
// reset) does not count, the status it asks for does.
class DiskDetach {
public:
    enum class Verdict : uint8_t { Wait, Detach, Refuse };
    static constexpr uint32_t QuietMs = 20, WaitMs = 1000;
    // transport: the disk's Bulk-Only Transport, null when the class is not set up. configured: the device
    // state is USBD_STATE_CONFIGURED. quietMs: since the last USB activity. waitedMs: since the wait began.
    static constexpr Verdict verdict(const USBD_MSC_BOT_HandleTypeDef *transport, bool configured, uint32_t quietMs,
                                     uint32_t waitedMs) {
        const bool complete = !transport || (transport->bot_state == USBD_BOT_IDLE && !rejected(transport));
        if (complete && quietMs >= QuietMs) return Verdict::Detach;
        if (failed(transport) && quietMs >= WaitMs) return Verdict::Detach;
        if (waitedMs < WaitMs) return Verdict::Wait;
        return configured ? Verdict::Refuse : Verdict::Detach;
    }

private:
    // The transport rejected the command (MSC_BOT_Abort: before its data, or a read that failed inside it)
    // or its wrapper (not valid: both pipes stay halted until a Reset Recovery). The state may be idle, but
    // the host has yet to clear a pipe and read the status, or to reset.
    static constexpr bool rejected(const USBD_MSC_BOT_HandleTypeDef *transport) {
        return transport->bot_status == USBD_BOT_STATUS_ABORTED || transport->bot_status == USBD_BOT_STATUS_ERROR;
    }
    // The command failed: rejected, a write that halted Bulk-Out, or a failed status on its way.
    static constexpr bool failed(const USBD_MSC_BOT_HandleTypeDef *transport) {
        return transport && (rejected(transport) || transport->bot_state == USBD_BOT_DATA_OUT_HALTED ||
                             transport->bot_state == USBD_BOT_FAILED_CSW);
    }
};
} // namespace openosc::usb
