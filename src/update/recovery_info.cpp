#include "openosc/update/recovery_info.hpp"

namespace openosc {
uint32_t RecoveryInfo::find(const volatile uint32_t *words, uint32_t count, const uint32_t (&marker)[4], uint32_t from) {
    for (uint32_t i = from; i + 4 <= count; ++i) {
        uint32_t matched = 0;
        while (matched < 4 && words[i + matched] == marker[matched]) ++matched;
        if (matched == 4) return i;
    }
    return count;
}
bool RecoveryInfo::version(const volatile uint32_t *words, uint32_t count, char (&version)[VersionBytes]) {
    constexpr uint32_t RecordWords = sizeof(Record) / sizeof(uint32_t);
    for (uint32_t at = find(words, count, Marker); at + RecordWords <= count; at = find(words, count, Marker, at + 1)) {
        unsigned length = 0;
        bool printable = true;
        for (unsigned i = 0; i < VersionBytes; ++i) {
            const auto byte = char(words[at + 4 + i / 4] >> (8 * (i % 4))); // Little-endian, as the image is.
            version[i] = byte;
            if (!byte) break;
            printable = printable && byte > ' ' && byte < 0x7f && byte != '"'; // SYST:REC:VERS? quotes it.
            ++length;
        }
        if (printable && length && length < VersionBytes) return true;
    }
    version[0] = 0;
    return false;
}
} // namespace openosc
