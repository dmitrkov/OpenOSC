#include "file_portal.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace openosc::companion {
namespace {
using files::Operation;
using files::Status;

bool receive(httpd_req_t *req, void *out, size_t size) {
    auto *bytes = static_cast<char *>(out);
    while (size) {
        const int got = httpd_req_recv(req, bytes, size);
        if (got <= 0) return false;
        size -= got;
        bytes += got;
    }
    return true;
}

using Session = FileSession;
// A path from the request: two length bytes, then the path, sent on in wire-sized parts.
Status path(httpd_req_t *req, Session &session, size_t &left, unsigned slot) {
    uint8_t header[2];
    if (left < sizeof header || !receive(req, header, sizeof header)) return Status::Invalid;
    const unsigned size = unsigned(header[0]) | unsigned(header[1]) << 8;
    if (!size || size >= files::PathBytes || left - sizeof header < size) return Status::Invalid;
    left -= sizeof header + size;
    unsigned processed = 0;
    while (processed < size) {
        uint8_t data[files::Chunk - 1];
        const unsigned take = std::min<unsigned>(sizeof data, size - processed);
        if (!receive(req, data, take)) return Status::Invalid;
        const auto result = session.pathPart(data, take, !processed, slot);
        if (result != Status::Ok) return result;
        processed += take;
    }
    return Status::Ok;
}

esp_err_t error(httpd_req_t *req, Status result) {
    const char *code = "500 Internal Server Error";
    const char *message = "SPI flash operation failed.";
    switch (result) {
    case Status::Invalid: code = "400 Bad Request"; message = "Invalid file path or request."; break;
    case Status::Missing: code = "404 Not Found"; message = "The file or folder was not found."; break;
    case Status::Busy: code = "503 Service Unavailable"; message = "Instrument or storage busy (or files being sent). End the local file operation or pause acquisition and retry."; break;
    case Status::Exists: code = "409 Conflict"; message = "A file or folder already uses this name."; break;
    case Status::Denied: code = "409 Conflict"; message = "The folder must be empty, or the item is read-only."; break;
    case Status::Full: code = "507 Insufficient Storage"; message = "SPI flash is full."; break;
    default: break;
    }
    httpd_resp_set_status(req, code);
    return httpd_resp_sendstr(req, message);
}

esp_err_t list(httpd_req_t *req, Session &session) {
    const auto opened = session.call(Operation::List);
    if (opened != Status::Ok) return error(req, opened);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    if (httpd_resp_sendstr_chunk(req, "[") != ESP_OK) return ESP_FAIL;
    bool first = true;
    for (;;) {
        Session::Entry entry;
        const auto result = session.next(entry);
        if (result == Status::End) break;
        if (result == Status::Skip) continue;
        if (result != Status::Ok) return ESP_FAIL;
        const bool directory = entry.directory;
        const unsigned long size = entry.size;
        const unsigned length = std::strlen(entry.name);
        const char *name = entry.name;
        // FatFs forbids ASCII control characters and quotes in names. Escape any unusual on-disk bytes.
        char row[2 * sizeof entry.name + 64];
        size_t at = 0;
        if (!first) row[at++] = ',';
        row[at++] = '[';
        row[at++] = '"';
        for (unsigned i = 0; i < length; ++i) {
            const char ch = name[i];
            if (ch == '"' || ch == '\\') row[at++] = '\\';
            row[at++] = uint8_t(ch) < ' ' ? '?' : ch;
        }
        std::snprintf(row + at, sizeof row - at, "\",%s,%lu]", directory ? "true" : "false", size);
        if (httpd_resp_sendstr_chunk(req, row) != ESP_OK) return ESP_FAIL;
        first = false;
    }
    if (httpd_resp_sendstr_chunk(req, "]") != ESP_OK) return ESP_FAIL;
    return httpd_resp_sendstr_chunk(req, nullptr);
}

esp_err_t download(httpd_req_t *req, Session &session) {
    uint32_t left = 0;
    bool malformed = false;
    const auto opened = session.download(left, malformed);
    if (malformed) return ESP_FAIL;
    if (opened != Status::Ok) return error(req, opened);
    httpd_resp_set_type(req, "application/octet-stream");
    while (left) {
        const uint8_t *data = nullptr;
        unsigned size = 0;
        if (session.read(data, size, left) != Status::Ok ||
            httpd_resp_send_chunk(req, reinterpret_cast<const char *>(data), size) != ESP_OK)
            return ESP_FAIL;
        left -= size;
    }
    return httpd_resp_sendstr_chunk(req, nullptr);
}
Status upload(httpd_req_t *req, Session &session, size_t left) {
    constexpr size_t BatchBytes = 1024; // Several wire writes from one HTTP read and mailbox call.
    std::unique_ptr<uint8_t[]> bytes(new (std::nothrow) uint8_t[std::min(left, BatchBytes)]);
    if (left && !bytes) return Status::Busy;
    uint8_t length[4];
    put32(length, left);
    auto result = session.call(Operation::Upload, length, sizeof length);
    if (result != Status::Ok) return result;
    while (left) {
        const unsigned take = std::min(BatchBytes, left);
        if (!receive(req, bytes.get(), take)) return Status::Io;
        result = session.call(Operation::Write, bytes.get(), take);
        if (result != Status::Ok) return result;
        left -= take;
    }
    return session.call(Operation::Commit);
}
}

esp_err_t serveFiles(httpd_req_t *req, FileMailbox &mailbox) {
    char action[16];
    if (httpd_req_get_hdr_value_str(req, "X-OpenOSC-Operation", action, sizeof action) != ESP_OK)
        return error(req, Status::Invalid);
    Session session(mailbox, pdMS_TO_TICKS(3000)); // The uploader may hold it for a file.
    if (!session.claimed()) return error(req, Status::Busy);
    size_t left = req->content_len;
    if (const auto result = path(req, session, left, 0); result != Status::Ok) return error(req, result);
    if (!std::strcmp(action, "list") && !left) return list(req, session);
    if (!std::strcmp(action, "download") && !left) return download(req, session);
    Status result = Status::Invalid;
    if (!std::strcmp(action, "upload")) result = upload(req, session, left);
    else if (!std::strcmp(action, "rename")) {
        result = path(req, session, left, 1);
        if (result == Status::Ok) result = left ? Status::Invalid : session.call(Operation::Rename);
    } else if (!left && !std::strcmp(action, "mkdir")) result = session.call(Operation::MakeDirectory);
    else if (!left && !std::strcmp(action, "remove")) result = session.call(Operation::Remove);
    if (result != Status::Ok) return error(req, result);
    return httpd_resp_sendstr(req, "OK");
}
}
