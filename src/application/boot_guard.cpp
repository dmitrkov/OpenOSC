#include "openosc/application/boot_guard.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/settings/run_mode.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/filesystem.hpp"
#include "openosc/storage/json_files.hpp"
#include "openosc/storage/layout.hpp"
#include <cstring>

namespace openosc {
namespace {
// The only contents the guard writes; anything else is not a valid guard file (Pending). One length, the
// shorter ones padded with spaces: each state then rewrites the file in place (fork #26, NOR wear; was
// a whole JsonFiles::write, two of them a start on 360 MHz).
constexpr const char Starting[] = "{\"profile\":2,\"state\":\"starting\"}";
constexpr const char Confirmed[] = "{\"profile\":2,\"state\":\"ok\"}      ";
constexpr const char Stopped[] = "{\"profile\":2,\"state\":\"stopped\"} ";
static_assert(sizeof Confirmed == sizeof Starting && sizeof Stopped == sizeof Starting, "The guard's states rewrite in place");
static_assert(OverclockedRunMode == 2, "The guard file names profile 2");
// A file an older build wrote has no padding: the text up to its `}` decides, spaces after it are ignored.
bool equal(const char *json, size_t bytes, const char *text) {
    const size_t length = std::strchr(text, '}') - text + 1;
    if (bytes < length || std::memcmp(json, text, length)) return false;
    for (size_t i = length; i < bytes; ++i)
        if (json[i] != ' ') return false;
    return true;
}
} // namespace

// Read only (JsonFiles::read): unlike the theme and calibration profiles, nothing is archived.
BootGuard::State BootGuard::read() {
    if (!fs_.mounted()) return State::Unreadable;
    // BOOT's pair; with neither there, the pair an older build left in SETTINGS.
    State state = State::Clear;
    if (read(storage::Layout::BootGuardFile, storage::Layout::BootGuardPrevious, state)) return state;
    read(storage::Layout::BootGuardOld, storage::Layout::BootGuardOldPrevious, state);
    return state;
}
// False: neither file is there (state Clear).
bool BootGuard::read(const char *path, const char *previous, State &state) {
    char json[64];
    size_t bytes = 0;
    switch (JsonFiles::read(path, json, sizeof json, bytes)) {
    case JsonFiles::ReadResult::StorageError: state = State::Unreadable; return true;
    case JsonFiles::ReadResult::BadSize: state = State::Pending; return true;
    case JsonFiles::ReadResult::Complete:
        state = equal(json, bytes, Confirmed) || equal(json, bytes, Stopped) ? State::Clear : State::Pending;
        return true;
    case JsonFiles::ReadResult::Missing: break;
    }
    // No current file: only a previous one means a write was cut between its renames.
    switch (JsonFiles::read(previous, json, sizeof json, bytes)) {
    case JsonFiles::ReadResult::Missing: state = State::Clear; return false;
    case JsonFiles::ReadResult::StorageError: state = State::Unreadable; return true;
    default: state = State::Pending; return true;
    }
}
// The older pair in SETTINGS is left as it is: no erase there, and an older build started again finds
// the state it last wrote.
// In place when the file is there at the states' length; else (the first time, an older build's file)
// the atomic writer, after which it is.
bool BootGuard::write(const char *text) {
    const size_t bytes = std::strlen(text);
    return fs_.mounted() && storage::ensureDirectory(storage::Layout::Boot) == FR_OK &&
           (JsonFiles::overwrite(storage::Layout::BootGuardFile, text, bytes) ||
            JsonFiles::write(storage::Layout::BootGuardFile, text, bytes));
}
bool BootGuard::arm() { return write(Starting); }
bool BootGuard::confirm() { return write(Confirmed); }
bool BootGuard::stop() { return write(Stopped); }

BootGuard::Start BootGuard::start(uint32_t requested, Setting &setting) {
    constexpr TextId Unavailable = TextId::BootGuardUnavailable, None = TextId::Count;
    if (requested != OverclockedRunMode) return {requested, false, None};
    switch (read()) {
    case State::Clear: return arm() ? Start{requested, true, None} : Start{0, false, Unavailable};
    case State::Unreadable: return {0, false, Unavailable}; // Not evidence of a failed start: nothing written.
    case State::Pending: break;
    }
    // The last start on 360 was not confirmed: never 360 now.
    if (!setting.saveRunMode(0)) return {0, false, TextId::BootGuardNotConfirmed};
    stop(); // Safe only now: the setting already says 200. A failed write leaves a harmless marker.
    return {0, false, TextId::BootGuardNotConfirmedSaved};
}
} // namespace openosc
