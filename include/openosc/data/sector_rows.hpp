#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace openosc {
// Rows (the waveform CSV's lines) packed into whole buffers (fork #26): each buffer a writer hands on is
// full but the last, so FatFs writes whole aligned sectors. A row that does not fit is split: its head
// ends this buffer, its rest starts the next. RowBytes: room for any row.
template <size_t RowBytes> class SectorRows {
public:
    // `fill` bytes already at the start of the first buffer (a header): the rows follow them.
    void begin(size_t fill) {
        fill_ = fill;
        carry_ = 0;
    }
    bool carrying() const { return carry_ != 0; } // A split row's rest waits for the next buffer.
    // `out` up to `capacity`: the header or a split row's rest, then rows while `more()` (`next(row, size)`
    // writes one and returns its length; 0: it cannot be written). False: such a row, or nothing to give.
    template <class More, class Next> bool fill(uint8_t *out, size_t capacity, size_t &bytes, More more, Next next) {
        bytes = fill_;
        fill_ = 0;
        if (carry_) {
            const size_t count = carry_ < capacity - bytes ? carry_ : capacity - bytes;
            std::memcpy(out + bytes, row_ + carryAt_, count);
            bytes += count;
            carryAt_ += count;
            carry_ -= count;
        }
        while (!carry_ && bytes < capacity && more()) {
            const size_t length = next(row_, sizeof row_);
            if (!length) return false;
            const size_t fit = length < capacity - bytes ? length : capacity - bytes;
            std::memcpy(out + bytes, row_, fit);
            bytes += fit;
            carryAt_ = fit;
            carry_ = length - fit;
        }
        return bytes != 0;
    }

private:
    char row_[RowBytes]{};
    size_t fill_ = 0, carryAt_ = 0, carry_ = 0;
};
} // namespace openosc
