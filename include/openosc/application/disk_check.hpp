#pragma once
#include <cstdint>

namespace openosc {
class BlockDevice;
// The application's first look at the volume, before anything creates /openosc (Checker::healRoot):
// a lost /openosc is linked back instead of a new empty tree taking its place, and its entry is kept out
// of the root sector the factory boot rewrites. Damaged (a lost /openosc it cannot link back, or a FAT
// not writable: chain or entry errors): the volume is not mounted, so nothing is written where
// Recovery's FAT CHECK has to decide first. Unchecked (no disk, a read error or the time limit): the mount goes on as before.
struct DiskCheck {
    enum class Result : uint8_t { Unchecked, Clean, Restored, Moved, Damaged };
    static Result run(BlockDevice& disk);
};
} // namespace openosc
