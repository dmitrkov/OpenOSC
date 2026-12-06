#pragma once
#include <cstddef>

namespace openosc {
class JsonFiles {
public:
    enum class ReadResult { Complete, Missing, BadSize, StorageError };
    static ReadResult read(const char* path, char* output, size_t capacity, size_t& bytes);
    static bool archiveBad(const char* path);
    // Atomic: a verified temporary replaces `path`; the replaced file is kept as previousPath().
    static bool write(const char* path, const char* text, size_t bytes);
    // `path`'s bytes replaced in place by as many (BootGuard's fixed-size states, fork #26): one data and
    // one directory block, no rename, no FAT. False, `path` as it was: missing, another size, an error.
    // Atomic only where a block write is (the journaled volume); the caller reads a torn file as invalid.
    static bool overwrite(const char* path, const char* text, size_t bytes);
    static constexpr size_t PathBytes = 112; // Any path these functions derive (.tmp, .previous, .bad.NNNN).
    // "dir/name.previous.ext" for "dir/name.ext"; false if it does not fit or `path` has no extension.
    static bool previousPath(const char* path, char* output, size_t size);
    // "dir/name.ext.tmp": write()'s verified copy before its renames; after a cut between them, with
    // `path` gone, the newest copy (fork #18).
    static bool temporaryPath(const char* path, char* output, size_t size);
    // write()'s last rename for a `path` that is gone: its verified .tmp takes the name. True if renamed.
    static bool finish(const char* path);
};
}
