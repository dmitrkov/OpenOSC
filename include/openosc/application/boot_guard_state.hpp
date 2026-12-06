#pragma once
#include <cstddef>
#include <cstring>

namespace openosc::boot_guard {
// The only contents BootGuard writes; anything else is not a valid guard file (Pending). One length, the
// shorter ones padded with spaces: each state then rewrites the file in place (fork #26, NOR wear; was
// a whole JsonFiles::write, two of them a start on 360 MHz).
inline constexpr char Starting[] = "{\"profile\":2,\"state\":\"starting\"}";
inline constexpr char Confirmed[] = "{\"profile\":2,\"state\":\"ok\"}      ";
inline constexpr char Stopped[] = "{\"profile\":2,\"state\":\"stopped\"} ";
static_assert(sizeof Confirmed == sizeof Starting && sizeof Stopped == sizeof Starting, "The guard's states rewrite in place");
// The file's bytes hold `state`. A file an older build wrote has no padding: the text up to its `}`
// decides, spaces after it are ignored. An older build reads a padded "ok" or "stopped" as unconfirmed:
// after a downgrade it saves 200 MHz (with its notice) until 360 is chosen again.
inline bool equal(const char *json, size_t bytes, const char *state) {
    const size_t length = std::strchr(state, '}') - state + 1;
    if (bytes < length || std::memcmp(json, state, length)) return false;
    for (size_t i = length; i < bytes; ++i)
        if (json[i] != ' ') return false;
    return true;
}
} // namespace openosc::boot_guard
