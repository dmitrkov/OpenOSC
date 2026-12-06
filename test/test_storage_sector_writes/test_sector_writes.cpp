// NOR wear (fork #26): files written in pieces that end inside a sector rewrote the first FAT sector for
// every 4 KiB they grew (FF_FS_TINY, ff.c "growing edge"), and two files written in turn pushed each
// other's sector out of the one window. storage::SectorBuffer hands FatFs whole aligned sectors only.
// The counts are the RAM disk's sector writes: on the device, each is a journaled write that erases
// the sector's home block.
#include "ram_disk.hpp"
#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/fat_write.hpp"
#include "openosc/storage/sector_buffer.hpp"
#include <memory>
#include <unity.h>

using openosc::storage::SectorBuffer;

namespace {
struct Quiet : openosc::fat::Observer {
    void progress(const char*, uint32_t, uint32_t) override {}
} quiet;

uint8_t sectorA[SectorBuffer::Bytes], sectorB[SectorBuffer::Bytes];

// Bytes that tell their own position: a misplaced or repeated piece shows in the comparison.
uint8_t pattern(uint32_t position, uint8_t seed) { return uint8_t(position * 31 + position / 251 + seed); }
std::vector<uint8_t> expected(uint32_t bytes, uint8_t seed) {
    std::vector<uint8_t> data(bytes);
    for (uint32_t i = 0; i < bytes; ++i) data[i] = pattern(i, seed);
    return data;
}

struct Writer {
    FIL file{};
    SectorBuffer buffer;
    uint32_t bytes = 0;
    uint8_t seed;
    Writer(uint8_t* sector, uint8_t seed) : buffer(sector), seed(seed) {}
    void open(const char* path) { TEST_ASSERT_EQUAL(FR_OK, f_open(&file, path, FA_CREATE_NEW | FA_WRITE)); }
    void append(UINT size) {
        static uint8_t piece[8192];
        for (UINT i = 0; i < size; ++i) piece[i] = pattern(bytes + i, seed);
        UINT written = 0;
        TEST_ASSERT_EQUAL(FR_OK, buffer.write(file, piece, size, written));
        TEST_ASSERT_EQUAL(size, written);
        bytes += size;
    }
    void sync() { TEST_ASSERT_EQUAL(FR_OK, buffer.sync(file)); }
    void close() {
        TEST_ASSERT_EQUAL(FR_OK, buffer.flush(file));
        TEST_ASSERT_EQUAL(FR_OK, f_close(&file));
    }
};

uint32_t fatWrites(const test::RamDisk& disk) { return disk.writes[test::fatfs.fatbase]; }

void checkFile(const char* path, uint32_t bytes, uint8_t seed) {
    std::vector<uint8_t> data;
    TEST_ASSERT_TRUE(test::readFile(path, data));
    TEST_ASSERT_EQUAL(bytes, data.size());
    TEST_ASSERT_TRUE(data == expected(bytes, seed));
}
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

// The waveform CSV: pieces of whole rows, 3916..4096 B (ScopeRecorder::csvRows), ~40 clusters.
void test_unaligned_pieces_write_the_fat_sector_once_per_sync_not_per_cluster() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    const uint32_t before = fatWrites(disk);
    Writer csv(sectorA, 1);
    csv.open("/CAP00001.TMP");
    for (int i = 0; i < 40; ++i) csv.append(3916 + (i % 3) * 60);
    csv.close();
    // The first piece's link (writeLinked's f_sync) and the closing f_sync: was one per cluster (~39).
    TEST_ASSERT_LESS_OR_EQUAL(2, fatWrites(disk) - before);
    checkFile("/CAP00001.TMP", csv.bytes, 1);
}

// The DMM log: a row per packet, synced every minute (DmmCsvLogger::SyncMs).
void test_small_appends_write_the_fat_sector_only_at_their_syncs() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    const uint32_t before = fatWrites(disk);
    Writer log(sectorA, 2);
    log.open("/DMM00001.TMP");
    unsigned syncs = 0;
    for (int i = 1; i <= 2400; ++i) { // ~200 KB, ~50 clusters.
        log.append(70 + i % 31);
        if (i % 300 == 0) { log.sync(); ++syncs; checkFile("/DMM00001.TMP", log.bytes, 2); }
    }
    log.close();
    TEST_ASSERT_LESS_OR_EQUAL(syncs + 2, fatWrites(disk) - before);
    checkFile("/DMM00001.TMP", log.bytes, 2);
}

// The DMM log and the DMM session at once: neither pushes the other's sector out of the window.
void test_two_files_written_in_turn_write_each_sector_about_once() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    const uint32_t before = disk.written();
    Writer log(sectorA, 3), session(sectorB, 4);
    log.open("/DMM00001.TMP");
    session.open("/SES00001.TMP");
    for (int i = 0; i < 3000; ++i) {
        log.append(64 + i % 17);
        if (i % 3 == 0) session.append(48 + i % 13);
    }
    log.close();
    session.close();
    const uint32_t sectors = (log.bytes + 4095) / 4096 + (session.bytes + 4095) / 4096;
    // Each data sector once, plus the links, the closing syncs and the directory: was one per switch (~4000).
    TEST_ASSERT_LESS_OR_EQUAL(sectors + 12, disk.written() - before);
    checkFile("/DMM00001.TMP", log.bytes, 3);
    checkFile("/SES00001.TMP", session.bytes, 4);
}

// A cut after a sync: the file keeps exactly the synced bytes, though its last sector was rewritten
// since with more of them.
void test_a_cut_after_a_sync_keeps_the_synced_bytes() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    Writer log(sectorA, 5);
    log.open("/DMM00001.TMP");
    for (int i = 0; i < 100; ++i) log.append(100);
    log.sync();
    const uint32_t synced = log.bytes;
    for (int i = 0; i < 60; ++i) log.append(100); // Past the synced tail's sector: it is rewritten whole.
    test::RamDisk cut;
    cut.bytes = disk.bytes;
    f_close(&log.file);
    test::unmount();
    TEST_ASSERT_TRUE(test::mount(cut));
    checkFile("/DMM00001.TMP", synced, 5);
    test::unmount();
    auto checker = std::make_unique<openosc::fat::Checker>(cut, quiet);
    TEST_ASSERT_TRUE(checker->check());
    TEST_ASSERT_FALSE(checker->report().blocked());
    TEST_ASSERT_EQUAL(0, checker->report().lostClusters);
}

// An upload of known size (the wireless module's ~100 B frames): its clusters taken in one run before the
// first byte, the FAT is not written again while it grows (as fonts install, resource_installer.cpp).
void test_a_preallocated_upload_in_small_frames_writes_the_fat_sector_at_most_twice() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    const uint32_t before = fatWrites(disk);
    const uint32_t size = 1024 * 1024 + 77;
    FIL file;
    TEST_ASSERT_EQUAL(FR_OK, f_open(&file, "/.WEB-UPLOAD.TMP", FA_CREATE_NEW | FA_WRITE));
    TEST_ASSERT_EQUAL(FR_OK, openosc::storage::preallocate(file, size));
    static uint8_t frame[109];
    for (uint32_t done = 0; done < size;) {
        const UINT n = size - done < sizeof frame ? UINT(size - done) : UINT(sizeof frame);
        for (UINT i = 0; i < n; ++i) frame[i] = pattern(done + i, 6);
        UINT written = 0;
        TEST_ASSERT_EQUAL(FR_OK, openosc::storage::writeLinked(file, frame, n, written));
        TEST_ASSERT_EQUAL(n, written);
        done += n;
    }
    TEST_ASSERT_EQUAL(FR_OK, f_close(&file));
    TEST_ASSERT_LESS_OR_EQUAL(2, fatWrites(disk) - before); // Was ~256 (one per cluster).
    checkFile("/.WEB-UPLOAD.TMP", size, 6);
}

// No run of free clusters long enough: the file grows as FatFs allocates, as before.
void test_preallocate_without_a_free_run_leaves_the_file_to_grow() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    FIL file;
    TEST_ASSERT_EQUAL(FR_OK, f_open(&file, "/BIG.TMP", FA_CREATE_NEW | FA_WRITE));
    TEST_ASSERT_EQUAL(FR_OK, openosc::storage::preallocate(file, 15u * 1024 * 1024)); // More than the volume.
    TEST_ASSERT_EQUAL(0, f_size(&file));
    UINT written = 0;
    static const uint8_t bytes[10] = {1, 2, 3};
    TEST_ASSERT_EQUAL(FR_OK, openosc::storage::writeLinked(file, bytes, sizeof bytes, written));
    TEST_ASSERT_EQUAL(FR_OK, f_close(&file));
    std::vector<uint8_t> data;
    TEST_ASSERT_TRUE(test::readFile("/BIG.TMP", data));
    TEST_ASSERT_EQUAL(sizeof bytes, data.size());
}

// A failed write or sync: what reached the file is not kept for a second flush, which would append the
// same bytes again to the .TMP a failure keeps (FatDataFile::cancel(true)).
void test_a_failed_sync_or_write_leaves_nothing_to_write_twice() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    Writer log(sectorA, 7);
    log.open("/DMM00001.TMP");
    for (int i = 0; i < 30; ++i) log.append(100);
    disk.failing = true;
    TEST_ASSERT_NOT_EQUAL(FR_OK, log.buffer.sync(log.file));
    TEST_ASSERT_EQUAL(0, log.buffer.pending());
    f_close(&log.file);
    test::unmount();

    test::RamDisk second;
    TEST_ASSERT_TRUE(test::format(second));
    TEST_ASSERT_TRUE(test::mount(second));
    Writer csv(sectorB, 8);
    csv.open("/CAP00001.TMP");
    second.failing = true; // The first whole sector cannot be written.
    static uint8_t piece[SectorBuffer::Bytes];
    UINT written = 0;
    TEST_ASSERT_NOT_EQUAL(FR_OK, csv.buffer.write(csv.file, piece, sizeof piece, written));
    TEST_ASSERT_EQUAL(0, csv.buffer.pending());
    f_close(&csv.file);
}

// A full volume: a whole sector that finds no cluster reports a short write (the writer's NoSpace); a
// tail that finds none is FR_DENIED at sync and flush.
void test_a_full_volume_reports_short_writes_and_denied_tails() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    FIL fill;
    TEST_ASSERT_EQUAL(FR_OK, f_open(&fill, "/FILL.BIN", FA_CREATE_NEW | FA_WRITE));
    static uint8_t chunk[SectorBuffer::Bytes];
    for (UINT written = sizeof chunk; written == sizeof chunk;)
        TEST_ASSERT_EQUAL(FR_OK, f_write(&fill, chunk, sizeof chunk, &written));
    TEST_ASSERT_EQUAL(FR_OK, f_lseek(&fill, f_size(&fill) - SectorBuffer::Bytes)); // One cluster free.
    TEST_ASSERT_EQUAL(FR_OK, f_truncate(&fill));
    TEST_ASSERT_EQUAL(FR_OK, f_close(&fill));

    Writer log(sectorA, 9);
    log.open("/DMM00001.TMP");
    log.append(SectorBuffer::Bytes); // The one free cluster.
    static uint8_t piece[SectorBuffer::Bytes];
    UINT written = 0;
    TEST_ASSERT_EQUAL(FR_OK, log.buffer.write(log.file, piece, sizeof piece, written));
    TEST_ASSERT_TRUE(written < sizeof piece);
    TEST_ASSERT_EQUAL(0, log.buffer.pending());
    TEST_ASSERT_EQUAL(FR_OK, log.buffer.write(log.file, piece, 100, written)); // A tail with no cluster left.
    TEST_ASSERT_EQUAL(FR_DENIED, log.buffer.sync(log.file));
    TEST_ASSERT_EQUAL(FR_OK, log.buffer.write(log.file, piece, 100, written));
    TEST_ASSERT_EQUAL(FR_DENIED, log.buffer.flush(log.file));
    f_close(&log.file);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_full_volume_reports_short_writes_and_denied_tails);
    RUN_TEST(test_a_failed_sync_or_write_leaves_nothing_to_write_twice);
    RUN_TEST(test_unaligned_pieces_write_the_fat_sector_once_per_sync_not_per_cluster);
    RUN_TEST(test_small_appends_write_the_fat_sector_only_at_their_syncs);
    RUN_TEST(test_two_files_written_in_turn_write_each_sector_about_once);
    RUN_TEST(test_a_cut_after_a_sync_keeps_the_synced_bytes);
    RUN_TEST(test_a_preallocated_upload_in_small_frames_writes_the_fat_sector_at_most_twice);
    RUN_TEST(test_preallocate_without_a_free_run_leaves_the_file_to_grow);
    return UNITY_END();
}
