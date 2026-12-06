#pragma once
#include "file_mailbox.hpp"
#include "openosc/companion/upload_queue.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <atomic>

namespace openosc::companion {
// Sends new screenshots and logs of the instrument to a Telegram bot and a webhook (fork #29): the files
// above the number last sent per kind (NVS), oldest first, read over the instrument link and posted as
// multipart as they are read. Runs in its own task while sending is on and the module is in Station mode.
class Uploader {
public:
    struct Report { // For the web page: the last file sent, skipped, or waiting after a failure.
        char file[40]{}, destination[12]{}, text[96]{};
        int status = 0;
    };
    struct View {
        bool enabled, telegram, webhook, online, stalled, settingsError;
        uint32_t limitKb;
        UploadState state;
        Report sent, skipped, failed;
    };
    explicit Uploader(FileMailbox &files) : files_(files) {}
    void initialize();
    // Saves the form's settings; a secret left empty keeps the stored one (clear*: remove it).
    bool configure(upload::Settings settings, bool clearTelegram, bool clearWebhook);
    // online: Station with an address and the instrument linked; timeValid: HTTPS can check certificates.
    void poll(bool online, bool timeValid);
    UploadState state() const;
    // Keeps the module awake: a file on its way, or files waiting for a network that is there (with the
    // time HTTPS needs: a network without the internet must not hold it awake), not for a busy instrument.
    bool busy() const {
        return sending_.load() || (enabled() && online_.load() && timeValid_.load() && !stalled_.load() && !empty_.load() &&
                                   !blocked_.load() && !settingsError_.load());
    }
    View view() const;

private:
    // Settings: a destination refused its settings (token, chat): nothing goes until they are saved again.
    enum class Result : uint8_t { Sent, Retry, Skip, Busy, Settings };
    struct Destination {
        const char *label;
        char url[256], authorization[160];
        upload::Field fields[2];
        unsigned count;
        const char *fileField;
    };
    static void runTask(void *context);
    void run();
    bool enabled() const { return enabled_.load(); }
    bool scan(); // False: the instrument's files could not be read now.
    Result send(unsigned kind, const upload::Pick &pick);
    Result available(const char *path, uint32_t size); // The instrument can give the file now (no network).
    Result post(const Destination &destination, const char *path, uint32_t size, Report &report);
    void storeNumbers();
    void storeDelivery();
    void report(Report &into, const char *file, const char *destination, int status, const char *text);

    FileMailbox &files_;
    StaticSemaphore_t mutexStorage_{};
    SemaphoreHandle_t mutex_ = xSemaphoreCreateMutexStatic(&mutexStorage_);
    TaskHandle_t task_ = nullptr;
    upload::Settings settings_{};
    upload::Numbers numbers_{};
    upload::Picks picks_[UploadKindCount]{};
    upload::Retry retry_{};
    upload::Delivery delivery_{};
    upload::BusyPause pause_{};
    Report sent_{}, skipped_{}, failed_{};
    Destination destinations_[2]{}; // The task's, off its stack.
    char head_[512]{}, tail_[64]{};
    std::atomic<bool> enabled_{false}, online_{false}, timeValid_{false}, scanned_{false}, empty_{false},
        sending_{false}, stalled_{false}, reconnected_{false}, forget_{false}, blocked_{false}, settingsError_{false};
};
}
