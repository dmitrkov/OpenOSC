#pragma once
#include "openosc/storage/layout.hpp"
#include "openosc/storage/numbered_files.hpp"
#include <cstring>

namespace openosc::companion {
// The files the Wireless Module sends (fork #29, developer 2026-12-06): screenshots, DMM sessions and logs,
// the Scope's CSV plain or gzipped; not the raw captures (they share CAP's numbers), never a .TMP. The
// module keeps the number of the last one sent per kind; the instrument wakes it after writing one.
struct UploadKind {
    const char *folder, *prefix;
    const char *extensions[2]; // Ends of the name it sends; null: no more.
};
inline constexpr UploadKind UploadKinds[] = {
    {storage::Layout::Screenshots, "SCR", {".PNG", nullptr}},
    {storage::Layout::Logs, "SES", {".CSV", nullptr}},
    {storage::Layout::Logs, "DMM", {".CSV", nullptr}},
    {storage::Layout::Captures, "CAP", {".CSV", ".CSV.GZ"}},
};
inline constexpr unsigned UploadKindCount = sizeof UploadKinds / sizeof *UploadKinds;

inline bool endsWithIgnoringCase(const char *text, const char *end) {
    const size_t length = std::strlen(text), size = std::strlen(end);
    if (size > length) return false;
    for (size_t i = 0; i < size; ++i) {
        char a = text[length - size + i], b = end[i];
        if (a >= 'a' && a <= 'z') a = char(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = char(b - 'a' + 'A');
        if (a != b) return false;
    }
    return true;
}
inline bool sameIgnoringCase(const char *a, const char *b, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = char(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z') y = char(y - 'a' + 'A');
        if (x != y) return false;
        if (!x) return true;
    }
    return true;
}
// The kind of `name` in `folder` (an index of UploadKinds), or UploadKindCount: not sent.
inline unsigned uploadKind(const char *folder, const char *name) {
    for (unsigned k = 0; k < UploadKindCount; ++k) {
        const auto &kind = UploadKinds[k];
        const size_t size = std::strlen(kind.folder);
        if (std::strlen(folder) != size || !sameIgnoringCase(folder, kind.folder, size) || !storage::fileNumber(name, kind.prefix))
            continue;
        for (const char *extension : kind.extensions)
            if (extension && endsWithIgnoringCase(name, extension)) return k;
    }
    return UploadKindCount;
}
// A full path ("/openosc/LOGS/SES00001.CSV"): the file directly in one of the kinds' folders.
inline bool uploadable(const char *path) {
    if (!path) return false;
    const char *slash = std::strrchr(path, '/');
    if (!slash || slash == path) return false;
    char folder[48];
    const size_t size = size_t(slash - path);
    if (size >= sizeof folder) return false;
    std::memcpy(folder, path, size);
    folder[size] = '\0';
    return uploadKind(folder, slash + 1) != UploadKindCount;
}
} // namespace openosc::companion
