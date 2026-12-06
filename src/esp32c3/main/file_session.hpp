#pragma once
#include "file_mailbox.hpp"
#include <algorithm>
#include <cstring>

namespace openosc::companion {
// One session with the instrument's files: the mailbox claimed for its whole length (the instrument keeps
// one open folder or file), Close sent at the end. Shared by the web page's Files and the uploader (fork #29).
class FileSession {
public:
    // keepAwake: the module's idle timer counts the session as use (the web page's Files).
    FileSession(FileMailbox &mailbox, TickType_t wait, bool keepAwake = true)
        : mailbox_(mailbox), claimed_(mailbox.claim(wait)), keepAwake_(keepAwake) {
        if (!claimed_) return;
        mailbox_.active(true);
        if (keepAwake_) mailbox_.keepAwake(true);
    }
    ~FileSession() {
        if (!claimed_) return;
        if (answered_) {
            Frame reply;
            mailbox_.call(files::Operation::Close, nullptr, 0, reply);
        }
        mailbox_.active(false);
        if (keepAwake_) mailbox_.keepAwake(false);
        mailbox_.release();
    }
    FileSession(const FileSession &) = delete;
    FileSession &operator=(const FileSession &) = delete;
    bool claimed() const { return claimed_; }
    files::Status call(files::Operation op, const uint8_t *bytes = nullptr, unsigned size = 0) {
        if (!claimed_ || !mailbox_.call(op, bytes, size, reply_) || reply_.size < 2) return files::Status::Busy;
        answered_ = true;
        return files::Status(reply_.data[1]);
    }
    // A part of path `slot` (0: the item, 1: a rename's target); `first` starts it.
    files::Status pathPart(const uint8_t *bytes, unsigned size, bool first, unsigned slot) {
        uint8_t data[files::Chunk];
        if (!size || size > sizeof data - 1) return files::Status::Invalid;
        data[0] = uint8_t(slot | (first ? 128 : 0));
        std::memcpy(data + 1, bytes, size);
        return call(files::Operation::Path, data, size + 1);
    }
    files::Status path(const char *text, unsigned slot = 0) {
        const unsigned size = std::strlen(text);
        if (!size || size >= files::PathBytes) return files::Status::Invalid;
        for (unsigned done = 0; done < size;) {
            const unsigned take = std::min<unsigned>(files::Chunk - 1, size - done);
            const auto result = pathPart(reinterpret_cast<const uint8_t *>(text) + done, take, !done, slot);
            if (result != files::Status::Ok) return result;
            done += take;
        }
        return files::Status::Ok;
    }
    struct Entry {
        bool directory = false;
        uint32_t size = 0;
        char name[256]{};
    };
    // The next entry of the folder List opened: Ok, End, Skip (an entry the instrument does not show).
    files::Status next(Entry &entry) {
        const auto result = call(files::Operation::Next);
        if (result != files::Status::Ok) return result;
        if (reply_.size < 9) return files::Status::Io;
        entry.directory = reply_.data[2] != 0;
        entry.size = get32(reply_.data + 3);
        const unsigned length = reply_.data[7];
        unsigned have = reply_.size - 8;
        if (have > length) return files::Status::Io;
        std::memcpy(entry.name, reply_.data + 8, have);
        while (have < length) {
            const uint8_t offset = have;
            if (call(files::Operation::Name, &offset, 1) != files::Status::Ok || reply_.size <= 2 ||
                unsigned(reply_.size - 2) > length - have) return files::Status::Io;
            std::memcpy(entry.name + have, reply_.data + 2, reply_.size - 2);
            have += reply_.size - 2;
        }
        entry.name[length] = '\0';
        return files::Status::Ok;
    }
    // The file of path 0 opened for reading: its size. `malformed`: an answer of the wrong size (as against
    // the instrument's own Io, a storage error).
    files::Status download(uint32_t &size, bool &malformed) {
        malformed = false;
        const auto result = call(files::Operation::Download);
        if (result != files::Status::Ok) return result;
        malformed = reply_.size != 6;
        if (malformed) return files::Status::Io;
        size = get32(reply_.data + 2);
        return files::Status::Ok;
    }
    // The next bytes of the file download() opened, at most `left`.
    files::Status read(const uint8_t *&data, unsigned &size, uint32_t left) {
        const auto result = call(files::Operation::Read);
        if (result != files::Status::Ok) return result;
        size = reply_.size - 2;
        if (!size || size > left) return files::Status::Io;
        data = reply_.data + 2;
        return files::Status::Ok;
    }
    const Frame &reply() const { return reply_; }

private:
    FileMailbox &mailbox_;
    const bool claimed_, keepAwake_;
    Frame reply_{};
    bool answered_ = false;
};
}
