#pragma once
#include "openosc/settings/preferences.hpp"
#include <cstddef>

namespace openosc {
class PreferencesJson {
public:
    // The file as saved (encodeFile): pretty, or compact, within PrettyBytes as v0.23.21 and earlier saved
    // every file, so a file that fit then is written byte for byte as then; a longer one compact within
    // MaxBytes. Compact fits all custom appearances, decoders, Scope shortcuts and DMM options (4854 bytes
    // at the longest). Earlier firmware refuses a file above PrettyBytes and falls back to its previous
    // copies. Storage uses the shared JSON text lease (JsonWorkspace::TextCapacity, 10241 bytes;
    // preferences_file.cpp asserts one file fits, setting_paths.cpp one in each half).
    // 4704 since the optional companion object (bve#443), 4800 since the time zone (bve#455) and 5000 since
    // the DMM's 3..24 h trend (bve#516), as upstream: its files are read here.
    static constexpr size_t PrettyBytes = 4800, MaxBytes = 5000;
    // The slot and string budgets share one pool within the existing STM32 allocation.
    // The reference setting uses one more slot and its key from the previous string reserve, as do the
    // Scope's and the DMM's Adjustment pop-ups (GitHub #395, #418): their slots take 48 string bytes.
    // The layout tests leave a fifth of the slots and StringReserve bytes free for strings.
    static constexpr size_t DocumentSlots = 343, StringBytes = 3360, StringReserve = 136;
    // `foreign` (ForeignLanguageBytes): display.language when it is a code this firmware does not have (a
    // newer one's language), else empty; `encode` writes it back while the language is English, so a
    // save here does not turn it into English for that firmware (fork #17).
    static constexpr size_t ForeignLanguageBytes = 16;
    static bool parse(const char* input, size_t bytes, Preferences& output, char* foreign = nullptr);
    // Pretty when it fits `capacity`, else compact; 0 when neither fits (no field is dropped).
    static size_t encode(const Preferences& values, char* output, size_t capacity, bool pretty = true,
                         const char* foreign = nullptr);
    // The settings file as saved (see PrettyBytes); `capacity` above MaxBytes. 0: not saved.
    static size_t encodeFile(const Preferences& values, char* output, size_t capacity, const char* foreign = nullptr);
};
}
