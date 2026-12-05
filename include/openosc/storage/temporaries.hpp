#pragma once

namespace openosc::storage {
// A web upload's staging file, beside its target (FileStorage).
constexpr const char* UploadStage = ".WEB-UPLOAD.TMP";
// At start, after the mount and before any writer runs (fork #19): deletes the .TMP files a cut or a
// failed write left in the writers' folders, which no list shows and nothing else deletes, and a web
// upload's stage in any folder under /openosc. Kept: DMM sessions and logs (SES*.TMP, DMM*.TMP: they
// sync every minute so that a cut keeps them) and JsonFiles' *.json.tmp (a settings candidate). `checkpoint` runs for every entry looked at (the
// watchdog). Returns how many were deleted.
unsigned sweepTemporaries(void (*checkpoint)() = nullptr);
} // namespace openosc::storage
