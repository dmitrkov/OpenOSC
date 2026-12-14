#include "openosc/settings/preferences_file.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/settings/preferences_json.hpp"
#include "openosc/settings/json_workspace.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/json_files.hpp"
#include <cstring>

namespace openosc {
bool PreferencesFile::readValid(const char* path, Preferences& output, bool& storageError, char* foreign) const {
    static_assert(PreferencesJson::MaxBytes + 1 <= JsonWorkspace::TextCapacity);
    JsonWorkspace::Text json; size_t bytes = 0; // Off the stack (JsonWorkspace).
    if (!json || JsonWorkspace::documentHeld()) { storageError = true; return false; } // Busy, not invalid.
    const auto read = JsonFiles::read(path, json.data(), PreferencesJson::MaxBytes + 1, bytes);
    storageError = read == JsonFiles::ReadResult::StorageError;
    return read == JsonFiles::ReadResult::Complete && PreferencesJson::parse(json.data(), bytes, output, foreign);
}
bool PreferencesFile::load() {
    // A busy workspace is unreadable now: nothing changes, nothing is archived or written.
    if (!JsonWorkspace::idle()) { error_ = TextId::MsgCannotReadSettingsJson; repaired_ = restored_ = false; return false; }
    values_ = Preferences{}; error_ = TextId::Count; repaired_ = restored_ = false;
    if (!fs_.mounted()) { error_ = TextId::MsgSettingsDiskIsNotAvailable; return false; }
    bool storageError = false;
    Preferences candidate;
    // foreign_ only with the values it came with: a failed reload keeps the one the file still has.
    char found[PreferencesJson::ForeignLanguageBytes] = "";
    const auto take = [&] { values_ = candidate; std::memcpy(foreign_, found, sizeof found); unread_ = false; };
    // A valid primary: read only, nothing written (SETCOPY is written by keepCopy(), at power-off).
    if (readValid(Path, candidate, storageError, found)) { take(); return true; }
    if (storageError) { error_ = TextId::MsgCannotReadSettingsJson; return false; }
    FILINFO info{};
    const FRESULT present = f_stat(Path, &info);
    if (present == FR_OK) { // Present but invalid: kept aside, never overwritten.
        if (!JsonFiles::archiveBad(Path)) { error_ = TextId::MsgCannotPreserveInvalidSettings; return false; }
        repaired_ = true;
    } else if (present == FR_NO_FILE || present == FR_NO_PATH) { // FR_NO_PATH: no SETTINGS folder, as JsonFiles::read.
        // Gone between JsonFiles::write's renames: its verified .tmp is the newest copy (fork #18). Its
        // rename finishes that write; nothing is written again, so no cut can truncate the only copy.
        char staged[JsonFiles::PathBytes];
        if (JsonFiles::temporaryPath(Path, staged, sizeof staged) && readValid(staged, candidate, storageError, found)) {
            take();
            JsonFiles::finish(Path);
            return true;
        }
        if (storageError) { error_ = TextId::MsgCannotReadSettingsJson; return false; }
    } else { error_ = TextId::MsgCannotReadSettingsJson; return false; }
    // settings.json's previous, then SETCOPY and its previous, then the builds 9-12 copy and its previous.
    // A missing or invalid primary is repaired by the save below (with SETCOPY): the one start-up write.
    const char *const files[] = {Path, storage::Layout::SettingsCopy, storage::Layout::SettingsCopyOld};
    char previous[JsonFiles::PathBytes];
    for (unsigned i = 1; i < 6; ++i) {
        const char *const path = !(i & 1) ? files[i / 2] : JsonFiles::previousPath(files[i / 2], previous, sizeof previous) ? previous : nullptr;
        if (!path) continue;
        if (readValid(path, candidate, storageError, found)) { take(); restored_ = true; break; }
        if (storageError) { error_ = TextId::MsgCannotReadSettingsJson; return false; }
    }
    if (!restored_) foreign_[0] = 0; // The defaults: no file had a language to keep.
    unread_ = false; // Read: none was valid, so the defaults are what the disk holds.
    if (!save(values_)) return false;
    keepCopy();
    return true;
}
bool PreferencesFile::save(const Preferences& values) {
    // Never read (fork #18): these values are not the disk's, and writing them would replace its own.
    // Only a load (Reload settings JSON, the next start) lifts it: `values` would still be the defaults.
    if (unread_) { error_ = TextId::MsgCannotReadSettingsJson; return false; }
    error_ = TextId::Count;
    if (!fs_.mounted() || storage::ensureDirectory(storage::Layout::Settings) != FR_OK) { error_ = TextId::MsgSettingsDiskIsNotAvailable; return false; }
    {
        JsonWorkspace::Text json; // Off the stack (JsonWorkspace); released before backup() takes it.
        const size_t bytes = json ? PreferencesJson::encodeFile(values, json.data(), PreferencesJson::MaxBytes + 1, foreign_) : 0;
        if (!bytes || !JsonFiles::write(Path, json.data(), bytes)) { error_ = TextId::MsgCannotSaveSettingsJson; return false; }
    }
    if (values.language != i18n::English) foreign_[0] = 0; // Saved: a language chosen here replaces a newer one's.
    values_ = values;
    return true;
}
// SETCOPY: at power-off and the Recovery handoff, whether or not a save was pending (a running save
// before it wrote the settings), and after the start-up repair; never by a running save, which would
// wear the copy with the file. Only from a file that reads back valid; written only when it differs.
void PreferencesFile::keepCopy() {
    if (unread_ || !fs_.mounted()) return;
    Preferences check; bool storageError = false;
    if (readValid(Path, check, storageError)) backup();
}
void PreferencesFile::backup() {
    JsonWorkspace::Text json;
    const size_t bytes = json ? PreferencesJson::encodeFile(values_, json.data(), PreferencesJson::MaxBytes + 1, foreign_) : 0;
    if (!bytes) return;
    const auto hash = [&](size_t n) { uint64_t h = 1469598103934665603ULL; for (size_t i = 0; i < n; ++i) h = (h ^ uint8_t(json.data()[i])) * 1099511628211ULL; return h; };
    const uint64_t wanted = hash(bytes);
    size_t stored = 0; // The same encoding byte for byte (padding makes a struct compare unreliable).
    const auto read = JsonFiles::read(storage::Layout::SettingsCopy, json.data(), JsonWorkspace::Text::capacity(), stored);
    if (read == JsonFiles::ReadResult::StorageError) return;
    if (read == JsonFiles::ReadResult::Complete && stored == bytes && hash(stored) == wanted) return;
    if (storage::ensureDirectory(storage::Layout::SettingsCopyDirectory) != FR_OK) return;
    if (PreferencesJson::encodeFile(values_, json.data(), PreferencesJson::MaxBytes + 1, foreign_) == bytes) JsonFiles::write(storage::Layout::SettingsCopy, json.data(), bytes);
}
}
