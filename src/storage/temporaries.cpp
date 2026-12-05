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
// A writer's temporary file left behind. Kept: a DMM session (DmmSessionRecorder::Prefix, resumed from
// its list, as session_reader.cpp reads them) and a DMM log ("DMM", DmmCsvLogger): both sync every
// minute so that a cut keeps what they wrote; and JsonFiles' copy.
bool leftBehind(const char* name) {
    return endsWith(name, ".TMP") && strncasecmp(name, "SES", 3) && strncasecmp(name, "DMM", 3)
        && !endsWith(name, ".json.tmp");
}
bool stage(const char* name) { return !strcasecmp(name, UploadStage); }
// Deletes the files in `folder` that `match`es; with `folders`, visits its subfolders for them as well.
unsigned sweep(const char* folder, bool (*match)(const char*), void (*checkpoint)(), bool folders = false) {
    DIR directory;
    FILINFO entry;
    unsigned deleted = 0;
    if (f_opendir(&directory, folder) != FR_OK) return 0;
    while (f_readdir(&directory, &entry) == FR_OK && entry.fname[0]) {
        if (checkpoint) checkpoint();
        char path[FF_MAX_LFN + 48];
        std::snprintf(path, sizeof path, "%s/%s", folder, entry.fname);
        if (entry.fattrib & AM_DIR) deleted += folders ? sweep(path, match, checkpoint) : 0;
        else if (match(entry.fname)) deleted += f_unlink(path) == FR_OK;
    }
    f_closedir(&directory);
    return deleted;
}
} // namespace

unsigned sweepTemporaries(void (*checkpoint)()) {
    // The folders the writers stage their .TMP in: web upload in the root, SCPI firmware upload in UPDATE,
    // screenshots, captures and logs, decoder and FRA CSV files, the font pack. Not BACKUP: Recovery's.
    const char* const folders[] = {Layout::Root, Layout::Update, Layout::Screenshots, Layout::Captures,
                                   Layout::Logs, Layout::Decode, Layout::Fra, FontPackFile::Directory};
    unsigned deleted = 0;
    for (const char* folder : folders) deleted += sweep(folder, leftBehind, checkpoint);
    // A web upload's stage beside its target: in whichever folder the upload went.
    return deleted + sweep(Layout::Root, stage, checkpoint, true);
}
} // namespace openosc::storage
