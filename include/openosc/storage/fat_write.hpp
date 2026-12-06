#pragma once
#include "ff.h"

namespace openosc::storage {
// f_write for a file written from its start (a .TMP on its way). FatFs records the start cluster and
// size in the directory entry only at f_sync or f_close, so a cut before them leaves the whole chain
// unlinked: lost clusters, which a repair can only link back as FILEnnnn.CHK. One f_sync after the
// first bytes links the chain to the entry; a later cut leaves a chain longer than the size, which a
// FAT repair cuts back to it (fork #19).
inline FRESULT writeLinked(FIL& file, const void* data, UINT bytes, UINT& written) {
    const bool first = f_tell(&file) == 0;
    const FRESULT result = f_write(&file, data, bytes, &written);
    return result == FR_OK && first && written ? f_sync(&file) : result;
}
// A new file's clusters in one run before its first byte, for a file of known size (an upload; fonts in
// ResourceInstaller): each later cluster boundary then only reads the FAT (ff.c create_chain follows the
// chain), however small the writes (fork #26). f_expand gives the file that size at once: a cut leaves
// a .TMP of that size, which sweepTemporaries removes. No free run that long (FR_DENIED): the file
// stays empty and grows as FatFs allocates.
inline FRESULT preallocate(FIL& file, FSIZE_t bytes) {
    const FRESULT result = f_expand(&file, bytes, 1);
    return result == FR_DENIED ? FR_OK : result;
}
} // namespace openosc::storage
