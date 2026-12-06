#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace openosc::companion {
// Holds a FreeRTOS mutex for a scope.
class MutexLock {
public:
    explicit MutexLock(SemaphoreHandle_t mutex) : mutex_(mutex) { xSemaphoreTake(mutex_, portMAX_DELAY); }
    ~MutexLock() { xSemaphoreGive(mutex_); }
    MutexLock(const MutexLock &) = delete;
    MutexLock &operator=(const MutexLock &) = delete;
private:
    SemaphoreHandle_t mutex_;
};
}
