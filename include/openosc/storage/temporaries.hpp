#pragma once

namespace openosc::storage {
// At start, after the mount and before any writer runs (fork #19): deletes the .TMP files a cut or a
// failed write left in the writers' folders, which no list shows and nothing else deletes. Kept: DMM
// sessions (SES*.TMP, resumed from their list) and JsonFiles' *.json.tmp (a settings candidate).
// Returns how many were deleted.
unsigned sweepTemporaries();
} // namespace openosc::storage
