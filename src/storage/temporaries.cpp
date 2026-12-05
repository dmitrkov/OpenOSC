#include "openosc/storage/temporaries.hpp"
#include "openosc/storage/font_pack_file.hpp"
#include "openosc/storage/layout.hpp"
#include "ff.h"
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace openosc::storage {
namespace {
bool endsWith(const char* name, const char* suffix) {
    const size_t length = std::strlen(name), tail = std::strlen(suffix);
    return length >= tail && !strcasecmp(name + length - tail, suffix);
}
// A writer's temporary file left behind: not a DMM session (DmmSessionRecorder::Prefix, resumed from its
// list, as session_reader.cpp reads them), not JsonFiles' copy.
bool leftBehind(const char* name) {
    return endsWith(name, ".TMP") && strncasecmp(name, "SES", 3) && !endsWith(name, ".json.tmp");
}
unsigned sweep(const char* folder) {
    DIR directory;
    FILINFO entry;
    unsigned deleted = 0;
    if (f_opendir(&directory, folder) != FR_OK) return 0;
    while (f_readdir(&directory, &entry) == FR_OK && entry.fname[0]) {
        if ((entry.fattrib & AM_DIR) || !leftBehind(entry.fname)) continue;
        char path[FF_MAX_LFN + 48];
        std::snprintf(path, sizeof path, "%s/%s", folder, entry.fname);
        deleted += f_unlink(path) == FR_OK;
    }
    f_closedir(&directory);
    return deleted;
}
} // namespace

unsigned sweepTemporaries() {
    // The folders the writers stage their .TMP in: web upload in the root, SCPI firmware upload in UPDATE,
    // screenshots, captures and logs, decoder and FRA CSV files, the font pack. Not BACKUP: Recovery's.
    const char* const folders[] = {Layout::Root, Layout::Update, Layout::Screenshots, Layout::Captures,
                                   Layout::Logs, Layout::Decode, Layout::Fra, FontPackFile::Directory};
    unsigned deleted = 0;
    for (const char* folder : folders) deleted += sweep(folder);
    return deleted;
}
} // namespace openosc::storage
