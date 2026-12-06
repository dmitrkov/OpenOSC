#include "uploader.hpp"
#include "file_session.hpp"
#include "mutex_lock.hpp"
#include "network_identity.hpp"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include <cstdio>
#include <cstring>

namespace openosc::companion {
namespace {
using files::Operation;
using files::Status;
using Lock = MutexLock;
constexpr char Namespace[] = "osc_upload", SettingsKey[] = "settings", KnownKey[] = "known";
constexpr char DeliveryFileKey[] = "dlv_file", DeliveredKey[] = "dlv";
constexpr const char *NumberKeys[] = {"n0", "n1", "n2", "n3"};
static_assert(sizeof NumberKeys / sizeof *NumberKeys == UploadKindCount, "A number per kind");
// ScanMs: files the instrument wrote while the module is awake are found at the next look.
constexpr uint32_t ScanMs = 60000, IdleMs = 500;
constexpr int TimeoutMs = 20000;

uint32_t milliseconds() { return esp_timer_get_time() / 1000; }
// The folders of UploadKinds, each once.
bool firstOfFolder(unsigned kind) {
    for (unsigned k = 0; k < kind; ++k)
        if (!std::strcmp(UploadKinds[k].folder, UploadKinds[kind].folder)) return false;
    return true;
}
}

void Uploader::initialize() {
    nvs_handle_t nvs;
    if (nvs_open(Namespace, NVS_READONLY, &nvs) != ESP_OK) return;
    upload::Settings settings;
    size_t size = sizeof settings;
    if (nvs_get_blob(nvs, SettingsKey, &settings, &size) == ESP_OK && size == sizeof settings && settings.valid()) {
        settings_ = settings;
        enabled_ = settings.enabled && (settings.telegram() || settings.webhook());
    }
    uint8_t known = 0;
    if (nvs_get_u8(nvs, KnownKey, &known) == ESP_OK) numbers_.known = known;
    for (unsigned k = 0; k < UploadKindCount; ++k) {
        uint32_t value = 0;
        if (nvs_get_u32(nvs, NumberKeys[k], &value) == ESP_OK) numbers_.sent[k] = value;
        else numbers_.known &= uint8_t(~(1u << k));
    }
    // A file one destination took before the module slept (fork #29): not sent there again.
    if (nvs_get_u32(nvs, DeliveryFileKey, &delivery_.id) != ESP_OK || nvs_get_u8(nvs, DeliveredKey, &delivery_.delivered) != ESP_OK)
        delivery_ = {};
    nvs_close(nvs);
}

bool Uploader::configure(upload::Settings settings, bool clearTelegram, bool clearWebhook) {
    upload::Settings stored;
    {
        Lock lock(mutex_);
        stored = settings_;
    }
    // Secrets are never shown back: an empty field keeps the stored value.
    if (clearTelegram) *settings.telegramToken = *settings.chatId = '\0';
    else {
        if (!*settings.telegramToken) std::memcpy(settings.telegramToken, stored.telegramToken, sizeof settings.telegramToken);
        if (!*settings.chatId) std::memcpy(settings.chatId, stored.chatId, sizeof settings.chatId);
    }
    if (clearWebhook) *settings.webhookUrl = *settings.webhookToken = '\0';
    else {
        if (!*settings.webhookUrl) std::memcpy(settings.webhookUrl, stored.webhookUrl, sizeof settings.webhookUrl);
        if (!*settings.webhookToken) std::memcpy(settings.webhookToken, stored.webhookToken, sizeof settings.webhookToken);
    }
    if (!settings.valid()) return false;
    nvs_handle_t nvs;
    if (nvs_open(Namespace, NVS_READWRITE, &nvs) != ESP_OK) return false;
    const bool saved = nvs_set_blob(nvs, SettingsKey, &settings, sizeof settings) == ESP_OK && nvs_commit(nvs) == ESP_OK;
    nvs_close(nvs);
    if (!saved) return false;
    const bool on = settings.enabled && (settings.telegram() || settings.webhook());
    Lock lock(mutex_);
    // Switched on again: the files written while it was off are not sent (developer, 2026-12-06).
    if (on && !enabled()) forget_ = true;
    settings_ = settings;
    enabled_ = on;
    scanned_ = false;
    reconnected_ = true; // A file stalled on the old settings goes with the new ones.
    settingsError_ = false;
    return true;
}

void Uploader::poll(bool online, bool timeValid) {
    if (online && !online_.load()) reconnected_ = true; // A stalled file goes again.
    online_ = online;
    timeValid_ = timeValid;
    // The TLS handshake runs on this stack, under the client's calls (the remote relay's task: 6 KiB).
    if (enabled() && online && !task_ && xTaskCreate(runTask, "uploader", 10240, this, tskIDLE_PRIORITY + 1, &task_) != pdPASS) {
        task_ = nullptr;
        ESP_LOGW("uploader", "Could not start the upload task");
    }
}

UploadState Uploader::state() const {
    if (!enabled()) return UploadState::Off;
    // Refused settings: nothing goes until they are saved again, so the instrument need not wake it for files.
    if (settingsError_.load()) return UploadState::Empty;
    // Until it has looked at the folders since it woke, there may be files: the instrument waits for it.
    return scanned_.load() && empty_.load() && !sending_.load() ? UploadState::Empty : UploadState::Pending;
}

Uploader::View Uploader::view() const {
    Lock lock(mutex_);
    return {settings_.enabled, settings_.telegram(), settings_.webhook(), online_.load(), stalled_.load(),
            settingsError_.load(), settings_.limitKb, state(), sent_, skipped_, failed_};
}

void Uploader::runTask(void *context) { static_cast<Uploader *>(context)->run(); }

void Uploader::run() {
    // The IDF client can log the request line, with the bot's token in it.
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_NONE);
    uint32_t scannedAt = 0;
    for (;;) {
        if (!enabled() || !online_.load() || settingsError_.load()) {
            vTaskDelay(pdMS_TO_TICKS(IdleMs));
            continue;
        }
        if (forget_.exchange(false)) {
            numbers_.forget();
            storeNumbers();
            scanned_ = false;
        }
        if (reconnected_.exchange(false)) {
            retry_.connected();
            stalled_ = false;
        }
        if (!scanned_.load() || milliseconds() - scannedAt >= ScanMs) {
            if (!scan()) { // The instrument's disk busy (its own browser, a host on USB).
                blocked_ = true;
                vTaskDelay(pdMS_TO_TICKS(pause_.next()));
                continue;
            }
            scannedAt = milliseconds();
        }
        unsigned kind = 0;
        while (kind < UploadKindCount && !picks_[kind].found()) ++kind;
        if (kind == UploadKindCount) {
            empty_ = true;
            blocked_ = false;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        empty_ = false;
        if (!retry_.due(milliseconds())) {
            stalled_ = retry_.stalled();
            vTaskDelay(pdMS_TO_TICKS(IdleMs));
            continue;
        }
        sending_ = true;
        const auto result = send(kind, picks_[kind].front());
        sending_ = false;
        blocked_ = result == Result::Busy; // Waiting for the instrument does not keep the module awake.
        if (result != Result::Busy) pause_.clear();
        switch (result) {
        case Result::Sent:
        case Result::Skip:
            numbers_.sent[kind] = picks_[kind].front().number;
            storeNumbers();
            if (delivery_.delivered) { // A partial delivery was stored: the file is done.
                delivery_ = {};
                storeDelivery();
            }
            retry_.done();
            picks_[kind].pop();
            if (!picks_[kind].found()) scanned_ = false; // Kept no more: from the folder again.
            break;
        case Result::Retry:
            retry_.failed(milliseconds());
            stalled_ = retry_.stalled();
            break;
        case Result::Busy: vTaskDelay(pdMS_TO_TICKS(pause_.next())); break;
        case Result::Settings: settingsError_ = true; break; // The file stays first in the queue.
        }
    }
}

bool Uploader::scan() {
    for (unsigned pass = 0; pass < 2; ++pass) {
        upload::Survey survey;
        for (unsigned folder = 0; folder < UploadKindCount; ++folder) {
            if (!firstOfFolder(folder)) continue;
            // A session per folder: the instrument takes a new path only once Close ended the listing.
            FileSession session(files_, pdMS_TO_TICKS(1000), false);
            if (!session.claimed()) return false;
            const char *path = UploadKinds[folder].folder;
            if (session.path(path) != Status::Ok) return false;
            const auto opened = session.call(Operation::List);
            if (opened == Status::Missing) continue; // Not made yet, or formatted: nothing there.
            if (opened != Status::Ok) return false;
            for (;;) {
                FileSession::Entry entry;
                const auto result = session.next(entry);
                if (result == Status::End) break;
                if (result == Status::Skip) continue;
                if (result != Status::Ok) return false;
                survey.entry(path, entry.name, entry.size, entry.directory, numbers_);
            }
        }
        bool changed = false;
        for (unsigned k = 0; k < UploadKindCount; ++k) changed |= numbers_.begin(k, survey.highest[k]);
        if (changed) { // A first look or a reset: the picks were made against the older numbers.
            storeNumbers();
            continue;
        }
        std::memcpy(picks_, survey.picks, sizeof picks_);
        scanned_ = true;
        return true;
    }
    return false;
}

Uploader::Result Uploader::send(unsigned kind, const upload::Pick &pick) {
    upload::Settings settings;
    {
        Lock lock(mutex_);
        settings = settings_;
    }
    if (!upload::withinLimit(pick.size, settings.limitKb)) {
        char text[sizeof Report::text];
        std::snprintf(text, sizeof text, "Larger than the %lu KB limit", (unsigned long)settings.limitKb);
        report(skipped_, pick.name, "limit", 0, text);
        return Result::Skip;
    }
    char path[64];
    std::snprintf(path, sizeof path, "%s/%s", UploadKinds[kind].folder, pick.name);
    // Before any connection (TLS takes seconds): the instrument can give the file now.
    if (const auto result = available(path, pick.size); result != Result::Sent) {
        if (result == Result::Skip) report(skipped_, pick.name, "instrument", 0, "Deleted before it was sent");
        return result;
    }
    const uint8_t delivered = delivery_.start(uint32_t(kind) << 24 | pick.number);
    char device[ApNameBytes + 1] = "OpenOSC";
    networkName(device);
    auto &destinations = destinations_; // Off the task's stack, which the TLS handshake needs.
    destinations[0] = destinations[1] = {};
    const bool use[2] = {settings.telegram(), settings.webhook()};
    auto &telegram = destinations[0];
    telegram.label = "Telegram";
    std::snprintf(telegram.url, sizeof telegram.url, "https://api.telegram.org/bot%s/sendDocument", settings.telegramToken);
    telegram.fields[0] = {"chat_id", settings.chatId};
    telegram.fields[1] = {"caption", pick.name};
    telegram.count = 2;
    telegram.fileField = "document";
    auto &webhook = destinations[1];
    webhook.label = "webhook";
    std::snprintf(webhook.url, sizeof webhook.url, "%s", settings.webhookUrl);
    if (*settings.webhookToken) std::snprintf(webhook.authorization, sizeof webhook.authorization, "Bearer %s", settings.webhookToken);
    webhook.fields[0] = {"device", device};
    webhook.count = 1;
    webhook.fileField = "file";
    bool skipped = false, sent = false;
    for (unsigned d = 0; d < 2; ++d) {
        if (!use[d] || (delivered & (1u << d))) continue;
        // HTTPS checks the certificate's dates: wait for the clock (SNTP in Station mode).
        if (!std::strncmp(destinations[d].url, "https://", 8) && !timeValid_.load()) return Result::Busy;
        Report result{};
        const auto outcome = post(destinations[d], path, pick.size, result);
        if (outcome == Result::Busy) return outcome;
        if (outcome == Result::Retry || outcome == Result::Settings) {
            report(failed_, pick.name, destinations[d].label, result.status, result.text);
            return outcome;
        }
        delivery_.done(d);
        if (d == 0 && use[1] && !(delivered & 2)) storeDelivery(); // Kept over a sleep while the webhook still fails.
        if (outcome == Result::Skip) {
            skipped = true;
            report(skipped_, pick.name, destinations[d].label, result.status, result.text);
        } else {
            sent = true;
            report(sent_, pick.name, destinations[d].label, result.status, "");
        }
    }
    return skipped && !sent ? Result::Skip : Result::Sent;
}

// Sent: the file opens with the folder's size; Skip: deleted; Busy: not now (a recording, a writer, the
// instrument's own browser), or changed since the folder was read (read again).
Uploader::Result Uploader::available(const char *path, uint32_t size) {
    FileSession session(files_, pdMS_TO_TICKS(5000), false);
    if (!session.claimed()) return Result::Busy;
    uint32_t left = 0;
    bool malformed = false;
    auto status = session.path(path);
    if (status == Status::Ok) status = session.download(left, malformed);
    if (status == Status::Missing) return Result::Skip;
    if (status != Status::Ok) return Result::Busy;
    if (left != size) {
        scanned_ = false;
        return Result::Busy;
    }
    return Result::Sent;
}

// The connection first, then the file's bytes in one session with the instrument: its file requests,
// which hold back captures, last only while the bytes are read. `size`: checked by available().
Uploader::Result Uploader::post(const Destination &destination, const char *path, uint32_t size, Report &result) {
    const char *name = std::strrchr(path, '/') + 1;
    const size_t headSize = upload::multipartHead(head_, sizeof head_, destination.fields, destination.count, destination.fileField, name);
    const size_t tailSize = upload::multipartTail(tail_, sizeof tail_);
    if (!headSize || !tailSize) return Result::Skip;
    esp_http_client_config_t config{};
    config.url = destination.url;
    config.method = HTTP_METHOD_POST;
    config.timeout_ms = TimeoutMs;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;
    const esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return Result::Retry;
    struct Cleanup {
        esp_http_client_handle_t client;
        ~Cleanup() {
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
        }
    } cleanup{client};
    char type[sizeof "multipart/form-data; boundary=" + sizeof upload::Boundary];
    std::snprintf(type, sizeof type, "multipart/form-data; boundary=%s", upload::Boundary);
    esp_http_client_set_header(client, "Content-Type", type);
    if (*destination.authorization) esp_http_client_set_header(client, "Authorization", destination.authorization);
    // The server's answer: also after it closed the connection early (413, 401 before the body), so a
    // refusal skips the file instead of holding the queue.
    const auto answer = [&]() {
        if (esp_http_client_fetch_headers(client) < 0) return Result::Retry;
        result.status = esp_http_client_get_status_code(client);
        const int read = esp_http_client_read(client, result.text, sizeof result.text - 1);
        result.text[read > 0 ? read : 0] = '\0';
        for (char *p = result.text; *p; ++p)
            if (*p < ' ' || *p > '~') *p = ' '; // Shown on the web page.
        switch (upload::classify(result.status, result.text)) {
        case upload::Outcome::Sent: return Result::Sent;
        case upload::Outcome::Skip: return Result::Skip;
        case upload::Outcome::Settings: return Result::Settings;
        default: return Result::Retry;
        }
    };
    if (esp_http_client_open(client, int(headSize + size + tailSize)) != ESP_OK) return Result::Retry;
    if (esp_http_client_write(client, head_, int(headSize)) != int(headSize)) return answer();
    {
        FileSession session(files_, pdMS_TO_TICKS(5000), false);
        if (!session.claimed()) return Result::Busy;
        uint32_t left = 0;
        bool malformed = false;
        auto status = session.path(path);
        if (status == Status::Ok) status = session.download(left, malformed);
        if (status == Status::Missing) return Result::Skip;
        if (status != Status::Ok) return Result::Busy;
        if (left != size) {
            scanned_ = false;
            return Result::Busy;
        }
        while (left) {
            const uint8_t *data = nullptr;
            unsigned got = 0;
            // Cut short, the request is incomplete and the server drops it: an attempt like a failed send.
            if (session.read(data, got, left) != Status::Ok) return Result::Retry;
            if (esp_http_client_write(client, reinterpret_cast<const char *>(data), int(got)) != int(got)) return answer();
            left -= got;
        }
    }
    if (esp_http_client_write(client, tail_, int(tailSize)) != int(tailSize)) return answer();
    return answer();
}

void Uploader::storeNumbers() {
    nvs_handle_t nvs;
    if (nvs_open(Namespace, NVS_READWRITE, &nvs) != ESP_OK) return;
    bool ok = nvs_set_u8(nvs, KnownKey, numbers_.known) == ESP_OK;
    for (unsigned k = 0; k < UploadKindCount; ++k) ok = ok && nvs_set_u32(nvs, NumberKeys[k], numbers_.sent[k]) == ESP_OK;
    if (ok) nvs_commit(nvs);
    nvs_close(nvs);
}

void Uploader::storeDelivery() {
    nvs_handle_t nvs;
    if (nvs_open(Namespace, NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_u32(nvs, DeliveryFileKey, delivery_.id) == ESP_OK && nvs_set_u8(nvs, DeliveredKey, delivery_.delivered) == ESP_OK)
        nvs_commit(nvs);
    nvs_close(nvs);
}

void Uploader::report(Report &into, const char *file, const char *destination, int status, const char *text) {
    Lock lock(mutex_);
    std::snprintf(into.file, sizeof into.file, "%s", file);
    std::snprintf(into.destination, sizeof into.destination, "%s", destination);
    std::snprintf(into.text, sizeof into.text, "%s", text);
    into.status = status;
}
}
