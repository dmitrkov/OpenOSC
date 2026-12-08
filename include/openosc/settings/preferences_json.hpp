#pragma once
#include "openosc/settings/preferences.hpp"
#include <cstddef>

namespace openosc {
class PreferencesJson {
public:
    // Compact formatting fits the file with all custom appearances, decoders and Scope
    // shortcuts. Use it when pretty formatting exceeds this limit. Storage uses the shared JSON text lease
    // (JsonWorkspace::TextCapacity, 10241 bytes; preferences_file.cpp asserts it fits).
    // 4704 since the optional companion object (bve#443) and 4800 since the time zone (bve#455), as upstream:
    // its files are read here.
    static constexpr size_t MaxBytes = 4800;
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
    static size_t encode(const Preferences& values, char* output, size_t capacity, bool pretty = true,
                         const char* foreign = nullptr);
};
}
