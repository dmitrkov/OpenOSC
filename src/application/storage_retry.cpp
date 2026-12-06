#include "openosc/application/storage_retry.hpp"
#include "openosc/platform/watchdog.hpp"
#include "openosc/storage/block_device.hpp"

namespace openosc {
void retryStorageStart(StorageRetry& retry, NorFlash& nor, BlockDevice& disk, uint32_t now) {
    if (!retry.due(now)) return; // The bound on a failing journal's tries is here, not in each caller.
    retry.tried(now);
    // Each step may wait out a NOR time out: progress between them, as the start does.
    if (!retry.norStarted()) {
        const bool started = nor.initialize();
        Watchdog::progress();
        if (!started) return;
        retry.norAnswered();
    }
    const bool ready = disk.initialize(); // The journal may finish a cut write, as at a start.
    Watchdog::progress();
    if (!ready) { retry.journalFailed(); return; }
    retry.recovered();
}
} // namespace openosc
