#pragma once
// The storage stack the firmware mounts, on the NOR in RAM (ram_nor.hpp): NorFlash → BlockDevice (its
// journal and erase counter) → FatFs's disk functions (fat_disk.cpp) → Filesystem. A volume is made as
// Recovery's FORMAT makes it (fat::Formatter); a restart is a new stack on the same NOR bytes, as after
// a power cut. Board's clock and service for the sources that call them. Include it in exactly one file
// of a test (ram_nor.hpp defines NorFlash's methods).
#include "fat_files.hpp"
#include "ram_nor.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/storage/block_device.hpp"
#include "openosc/storage/fat/formatter.hpp"
#include "openosc/storage/filesystem.hpp"
#include <memory>
#include <unity.h>

namespace test {
inline uint32_t now = 0; // Board::milliseconds(): the test moves it.

struct Stack {
    openosc::NorFlash nor;
    openosc::BlockDevice disk{nor};
    openosc::Filesystem fs{disk};
    bool norReady = false, diskReady = false;
    // As the application's start: the NOR, then the disk (the journal may replay a cut write).
    Stack() {
        norReady = nor.initialize();
        diskReady = norReady && disk.initialize();
    }
    ~Stack() { fs.unmount(); }
};

// A fresh 16 MiB NOR formatted by Recovery's FORMAT: the protected volume, its journal on.
// Asserted after the stack is gone: a failed assertion leaves no FatFs pointer to it.
inline void format() {
    nor = {};
    const char* error = "NO DISK";
    bool complete = false;
    {
        Stack stack;
        if (stack.diskReady) {
            openosc::fat::Formatter formatter(stack.disk, stack.fs);
            if (formatter.begin()) while (formatter.busy()) formatter.service();
            complete = formatter.state() == openosc::fat::Formatter::State::Complete && stack.disk.journaled();
            error = formatter.error() ? formatter.error() : "JOURNAL OFF";
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(complete, error);
}

// The stack after a restart, mounted with the standard directories (as the application's start).
inline std::unique_ptr<Stack> mounted() {
    auto stack = std::make_unique<Stack>();
    TEST_ASSERT_TRUE_MESSAGE(stack->diskReady, stack->disk.error());
    TEST_ASSERT_TRUE(stack->disk.journaled());
    TEST_ASSERT_TRUE(stack->fs.mountPrepared());
    return stack;
}
} // namespace test

namespace openosc {
void Board::service() {}
uint32_t Board::milliseconds() { return test::now; }
} // namespace openosc
