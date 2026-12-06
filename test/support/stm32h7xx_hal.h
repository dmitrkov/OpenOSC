#pragma once
// Host tests only (native_storage, -Itest/support): the HAL types the storage headers name. Nothing here
// talks to hardware; test/support/ram_nor.hpp defines NorFlash over RAM.
typedef struct {
    int unused;
} SPI_HandleTypeDef;
