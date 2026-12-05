#pragma once
#include "ff.h"

namespace openosc::storage {
// f_write for a file written from its start (a .TMP on its way). FatFs records the start cluster and
// size in the directory entry only at f_sync or f_close, so a cut before them leaves the whole chain
// unlinked: lost clusters, freed by a repair. One f_sync after the first bytes links the chain to the
// entry; a later cut leaves a chain longer than the size, which a FAT repair keeps (fork #19).
inline FRESULT writeLinked(FIL& file, const void* data, UINT bytes, UINT& written) {
    const bool first = f_tell(&file) == 0;
    const FRESULT result = f_write(&file, data, bytes, &written);
    return result == FR_OK && first && written ? f_sync(&file) : result;
}
} // namespace openosc::storage
