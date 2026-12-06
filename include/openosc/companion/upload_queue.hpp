#pragma once
#include "openosc/companion/upload_files.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

// What the Wireless Module sends next and how (fork #29, developer 2026-12-06). No ESP-IDF here: the
// module's uploader (src/esp32c3/main/uploader.cpp) does the wire, the network and NVS around it.
namespace openosc::companion::upload {
inline constexpr unsigned Attempts = 3;
inline constexpr uint32_t PauseMs = 30000; // Between attempts.
inline constexpr uint32_t DefaultLimitKb = 1024, MaxLimitKb = 10240;
inline constexpr char Boundary[] = "OpenOSC-upload-5f3b9c";

// The number of the last file sent per kind (UploadKinds), kept in NVS: the queue is every file above it.
struct Numbers {
    uint32_t sent[UploadKindCount]{};
    uint8_t known = 0; // A bit per kind: a number was taken.
    // The highest number of the kind's prefix in its folder now. The first look (or the first after sending
    // was switched on again) takes it: files already there are not sent. A lower one (the newest files
    // deleted, the volume formatted) starts the kind again from there. True: changed, to be stored.
    bool begin(unsigned kind, uint32_t highest) {
        const uint8_t bit = uint8_t(1u << kind);
        if ((known & bit) && highest >= sent[kind]) return false;
        sent[kind] = highest;
        known |= bit;
        return true;
    }
    void forget() { known = 0; }
};

struct Pick {
    uint32_t number = 0, size = 0;
    char name[40]{};
};
// The oldest files of a kind above the last one sent, up to Capacity in order: after one goes, the next
// without reading the folder again over the instrument link.
class Picks {
public:
    static constexpr unsigned Capacity = 8;
    void consider(uint32_t after, const char *name, uint32_t number, uint32_t size) {
        if (number <= after || std::strlen(name) >= sizeof Pick::name) return;
        unsigned at = count_;
        while (at && items_[at - 1].number > number) --at;
        if (at == Capacity) return;
        const unsigned last = count_ < Capacity ? count_ : Capacity - 1;
        for (unsigned i = last; i > at; --i) items_[i] = items_[i - 1];
        items_[at] = {number, size, {}};
        std::strcpy(items_[at].name, name);
        if (count_ < Capacity) ++count_;
    }
    bool found() const { return count_ != 0; }
    const Pick &front() const { return items_[0]; }
    void pop() {
        if (!count_) return;
        for (unsigned i = 1; i < count_; ++i) items_[i - 1] = items_[i];
        --count_;
    }
private:
    Pick items_[Capacity]{};
    unsigned count_ = 0;
};

// One look at a folder: per kind, the highest number of its prefix (any extension, a .TMP being written)
// and the files to send.
struct Survey {
    uint32_t highest[UploadKindCount]{};
    Picks picks[UploadKindCount]{};
    void entry(const char *folder, const char *name, uint32_t size, bool directory, const Numbers &numbers) {
        if (directory) return;
        const unsigned sent = uploadKind(folder, name);
        for (unsigned k = 0; k < UploadKindCount; ++k) {
            if (std::strcmp(UploadKinds[k].folder, folder)) continue;
            const uint32_t number = storage::fileNumber(name, UploadKinds[k].prefix);
            if (number > highest[k]) highest[k] = number;
            if (sent == k) picks[k].consider(numbers.sent[k], name, number, size);
        }
    }
};

// The destinations that took the file being sent, kept over the module's sleep: a file Telegram took is
// not sent there again while a webhook still fails.
struct Delivery {
    uint32_t id = 0; // Kind << 24 | number.
    uint8_t delivered = 0;
    uint8_t start(uint32_t file) {
        if (file != id) { id = file; delivered = 0; }
        return delivered;
    }
    void done(unsigned destination) { delivered |= uint8_t(1u << destination); }
};

// Pauses while the instrument cannot give the file (a recording, its own browser): from 5 s, doubling to 5 min.
class BusyPause {
public:
    uint32_t next() {
        const uint32_t pause = pause_;
        pause_ = pause_ >= Max / 2 ? Max : pause_ * 2;
        return pause;
    }
    void clear() { pause_ = First; }
private:
    static constexpr uint32_t First = 5000, Max = 300000;
    uint32_t pause_ = First;
};

// An HTTP answer (0 or less: none, the network or a timeout) and its body. 408 and 429 (Telegram's rate
// limit), 5xx and a redirect (the URL's fault) wait. Settings: the destination's settings are wrong (a token
// 401/403/404, Telegram's "chat not found"), not the file: it waits for corrected settings (developer
// 2026-12-06). Any other answer outside 2xx is about the file and will not change: skipped and shown.
enum class Outcome : uint8_t { Sent, Retry, Skip, Settings };
inline Outcome classify(int status, const char *body = nullptr) {
    if (status >= 200 && status < 300) return Outcome::Sent;
    if (status <= 0 || (status >= 300 && status < 400) || status == 408 || status == 429 || status >= 500) return Outcome::Retry;
    if (status == 401 || status == 403 || status == 404 || (status == 400 && body && std::strstr(body, "chat not found")))
        return Outcome::Settings;
    return Outcome::Skip;
}

// Attempts at one file: Attempts, PauseMs apart; then it waits for the next connection to the network.
class Retry {
public:
    bool due(uint32_t now) const { return !stalled() && (!attempts_ || int32_t(now - nextAt_) >= 0); }
    void failed(uint32_t now) { ++attempts_; nextAt_ = now + PauseMs; }
    bool stalled() const { return attempts_ >= Attempts; }
    void connected() { attempts_ = 0; } // Wi-Fi joined again: a stalled file goes again.
    void done() { attempts_ = 0; }      // Sent or skipped: the next file starts afresh.
private:
    unsigned attempts_ = 0;
    uint32_t nextAt_ = 0;
};

inline bool withinLimit(uint32_t bytes, uint32_t limitKb) { return uint64_t(bytes) <= uint64_t(limitKb) * 1024; }

inline const char *contentType(const char *name) {
    if (endsWithIgnoringCase(name, ".PNG")) return "image/png";
    if (endsWithIgnoringCase(name, ".GZ")) return "application/gzip";
    return "text/csv";
}

struct Field { const char *name, *value; };
// The parts before the file's bytes (RFC 7578), the file's part last; 0 when `out` is too small.
inline size_t multipartHead(char *out, size_t capacity, const Field *fields, unsigned count, const char *fileField,
                            const char *fileName) {
    size_t used = 0;
    const auto add = [&](const char *format, auto... values) {
        if (used >= capacity) return false;
        const int wrote = std::snprintf(out + used, capacity - used, format, values...);
        if (wrote < 0 || size_t(wrote) >= capacity - used) { used = capacity; return false; }
        used += size_t(wrote);
        return true;
    };
    for (unsigned i = 0; i < count; ++i)
        if (!add("--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n", Boundary, fields[i].name, fields[i].value))
            return 0;
    if (!add("--%s\r\nContent-Disposition: form-data; name=\"%s\"; filename=\"%s\"\r\nContent-Type: %s\r\n\r\n", Boundary,
             fileField, fileName, contentType(fileName)))
        return 0;
    return used;
}
inline size_t multipartTail(char *out, size_t capacity) {
    const int wrote = std::snprintf(out, capacity, "\r\n--%s--\r\n", Boundary);
    return wrote > 0 && size_t(wrote) < capacity ? size_t(wrote) : 0;
}

// The settings of the web page's Upload form, kept in the module's NVS (namespace osc_upload). Secrets are
// never shown back. Every text goes into a URL, a multipart field or a header: checked here.
struct Settings {
    bool enabled = false;
    uint32_t limitKb = DefaultLimitKb;
    char telegramToken[64]{}, chatId[40]{}, webhookUrl[192]{}, webhookToken[128]{};

    bool telegram() const { return *telegramToken && *chatId; }
    bool webhook() const { return *webhookUrl; }
    bool valid() const {
        return limitKb >= 1 && limitKb <= MaxLimitKb && terminated() && (!*telegramToken == !*chatId) &&
               (!*telegramToken || botToken(telegramToken)) && (!*chatId || chat(chatId)) &&
               (!*webhookUrl || url(webhookUrl)) && (!*webhookToken || (*webhookUrl && visible(webhookToken)));
    }

private:
    static bool digit(char c) { return c >= '0' && c <= '9'; }
    static bool word(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
    bool terminated() const {
        return std::memchr(telegramToken, 0, sizeof telegramToken) && std::memchr(chatId, 0, sizeof chatId) &&
               std::memchr(webhookUrl, 0, sizeof webhookUrl) && std::memchr(webhookToken, 0, sizeof webhookToken);
    }
    // "<bot id>:<secret>" as BotFather gives it.
    static bool botToken(const char *text) {
        const char *p = text;
        while (digit(*p)) ++p;
        if (p - text < 5 || *p++ != ':') return false;
        const char *secret = p;
        while (word(*p) || *p == '-') ++p;
        return !*p && p - secret >= 30;
    }
    // A chat's number (negative for groups and channels) or a public channel's @name.
    static bool chat(const char *text) {
        const char *p = text;
        if (*p == '@') {
            while (word(*++p)) {}
            return !*p && p - text >= 5;
        }
        if (*p == '-') ++p;
        const char *digits = p;
        while (digit(*p)) ++p;
        return !*p && p > digits && p - digits <= 20;
    }
    // Printable ASCII without spaces, quotes or a backslash: safe in a URL and an HTTP header.
    static bool visible(const char *text) {
        for (const char *p = text; *p; ++p)
            if (*p < '!' || *p > '~' || *p == '"' || *p == '\\') return false;
        return true;
    }
    static bool url(const char *text) {
        const bool plain = !std::strncmp(text, "http://", 7), secure = !std::strncmp(text, "https://", 8);
        return (plain || secure) && std::strlen(text) > (secure ? 8u : 7u) && visible(text);
    }
};
} // namespace openosc::companion::upload
