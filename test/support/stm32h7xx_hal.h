#pragma once
// Host tests only (native_storage, native_usb, -Itest/support): the HAL names the storage and USB headers
// use. Nothing here talks to hardware; test/support/ram_nor.hpp defines NorFlash over RAM.
typedef struct {
    int unused;
} SPI_HandleTypeDef;
#ifndef __IO
#define __IO volatile
#endif
#ifndef __PACKED
#define __PACKED __attribute__((packed))
#endif
#ifndef __STATIC_INLINE
#define __STATIC_INLINE static inline
#endif
#ifndef UNUSED
#define UNUSED(x) ((void)(x))
#endif
