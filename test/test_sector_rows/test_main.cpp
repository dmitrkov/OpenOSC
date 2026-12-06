// The waveform CSV in whole sectors (fork #26): rows packed into full buffers, a row that does not fit
// split across two, the header first. Joined, the buffers must be the header and the rows byte for byte:
// no row lost, repeated or cut short.
#include "openosc/data/sector_rows.hpp"
#include <cstdio>
#include <string>
#include <vector>
#include <unity.h>

using openosc::SectorRows;

namespace {
constexpr size_t RowBytes = 64;
// Row i: "i,<i % 50 x's>\r\n", 4..60 bytes.
std::string row(unsigned i) { return std::to_string(i) + "," + std::string(i % 50, 'x') + "\r\n"; }

struct Source {
    unsigned next = 0, rows, failAt;
    Source(unsigned rows, unsigned failAt = ~0u) : rows(rows), failAt(failAt) {}
    bool more() const { return next < rows; }
    size_t make(char *out, size_t size) {
        if (next == failAt) return 0;
        const std::string text = row(next);
        if (text.size() >= size) return 0;
        text.copy(out, text.size());
        ++next;
        return text.size();
    }
};

// Every buffer up to `capacity`, joined; `header` first in the first one. Each but the last is full.
std::string pack(SectorRows<RowBytes> &rows, Source &source, size_t capacity, const std::string &header = "") {
    std::vector<uint8_t> buffer(capacity);
    header.copy(reinterpret_cast<char *>(buffer.data()), header.size());
    rows.begin(header.size());
    std::string joined;
    size_t bytes = 0;
    bool last = false;
    while (rows.fill(buffer.data(), capacity, bytes, [&] { return source.more(); },
                     [&](char *out, size_t size) { return source.make(out, size); })) {
        TEST_ASSERT_FALSE_MESSAGE(last, "a short buffer before the last");
        last = bytes < capacity;
        joined.append(reinterpret_cast<char *>(buffer.data()), bytes);
        if (!source.more() && !rows.carrying()) break;
    }
    return joined;
}
std::string expected(unsigned count, const std::string &header = "") {
    std::string text = header;
    for (unsigned i = 0; i < count; ++i) text += row(i);
    return text;
}
} // namespace

void setUp() {}
void tearDown() {}

void test_rows_in_whole_sectors_join_to_the_same_bytes() {
    SectorRows<RowBytes> rows;
    Source source(3000);
    const std::string header = "# header\r\nindex,text\r\n";
    TEST_ASSERT_TRUE(pack(rows, source, 4096, header) == expected(3000, header));
}

// Buffers smaller than a row: a row's rest spans several buffers.
void test_rows_split_over_buffers_smaller_than_a_row() {
    SectorRows<RowBytes> rows;
    Source source(500);
    TEST_ASSERT_TRUE(pack(rows, source, 37) == expected(500));
}

// A record that ends exactly at a buffer's end: no empty buffer, nothing carried.
void test_rows_that_end_on_a_buffer_end_leave_nothing_carried() {
    SectorRows<RowBytes> rows;
    Source source(1);
    const std::string first = row(0); // "0,\r\n": 4 bytes.
    std::vector<uint8_t> buffer(first.size());
    size_t bytes = 0;
    rows.begin(0);
    TEST_ASSERT_TRUE(rows.fill(buffer.data(), buffer.size(), bytes, [&] { return source.more(); },
                               [&](char *out, size_t size) { return source.make(out, size); }));
    TEST_ASSERT_EQUAL(first.size(), bytes);
    TEST_ASSERT_FALSE(rows.carrying());
    TEST_ASSERT_FALSE(rows.fill(buffer.data(), buffer.size(), bytes, [&] { return source.more(); },
                                [&](char *out, size_t size) { return source.make(out, size); }));
}

// A row that cannot be written: the fill fails, as Csv::scope's 0 did.
void test_a_row_that_cannot_be_written_fails_the_fill() {
    SectorRows<RowBytes> rows;
    Source source(100, 42);
    std::vector<uint8_t> buffer(4096);
    size_t bytes = 0;
    rows.begin(0);
    TEST_ASSERT_FALSE(rows.fill(buffer.data(), buffer.size(), bytes, [&] { return source.more(); },
                                [&](char *out, size_t size) { return source.make(out, size); }));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_rows_in_whole_sectors_join_to_the_same_bytes);
    RUN_TEST(test_rows_split_over_buffers_smaller_than_a_row);
    RUN_TEST(test_rows_that_end_on_a_buffer_end_leave_nothing_carried);
    RUN_TEST(test_a_row_that_cannot_be_written_fails_the_fill);
    return UNITY_END();
}
