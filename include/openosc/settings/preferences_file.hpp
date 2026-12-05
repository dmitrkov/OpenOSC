#pragma once
#include "openosc/i18n/text.hpp"
#include "openosc/settings/preferences.hpp"
#include "openosc/settings/preferences_json.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/filesystem.hpp"

namespace openosc {
// The settings: only /openosc/SETTINGS/settings.json, written atomically by JsonFiles::write (verified
// temporary, the replaced file kept as settings.previous.json). No raw flash area: the SPI flash holds
// one FAT superfloppy and nothing outside its files.
class PreferencesFile {
public:
    explicit PreferencesFile(Filesystem& fs) : fs_(fs) {}
    // The JSON; when it is missing or invalid (archived as settings.bad.NNNN.json), the valid previous
    // copy, else the defaults, written as the new JSON. A read error keeps the defaults and writes nothing.
    bool load();
    bool save(const Preferences& values); // False only when the JSON was not written. Not SETCOPY: keepCopy().
    void keepCopy(); // SETCOPY from the saved file, when it differs: power-off and the Recovery handoff.
    void forgetForeignLanguage() { foreign_[0] = 0; } // Settings > Restore defaults: English is meant.
    const Preferences& values() const { return values_; }
    // The last failure in the language in force when it is read (nullptr: none): a message kept on
    // screen follows a language switch.
    const char* error() const { return error_ == TextId::Count ? nullptr : tr(error_); }
    bool repaired() const { return repaired_; } // An invalid JSON was archived.
    bool restored() const { return restored_; } // The values came from a previous or backup copy.
private:
    static constexpr const char* Path = storage::Layout::SettingsFile;
    bool readValid(const char* path, Preferences& output, bool& storageError, char* foreign = nullptr) const;
    void backup();
    Filesystem& fs_;
    Preferences values_;
    // A newer firmware's language as the loaded file had it, written back until another one is saved
    // (PreferencesJson; fork #17). Not in Preferences: its size is fixed.
    char foreign_[PreferencesJson::ForeignLanguageBytes]{};
    TextId error_ = TextId::Count;
    bool repaired_ = false, restored_ = false;
    // A load that could not read the files (not mounted, storage error, busy): save() writes nothing
    // until a load reads them, or the defaults would replace settings still on the disk (fork #18).
    bool unread_ = true;
};
}
