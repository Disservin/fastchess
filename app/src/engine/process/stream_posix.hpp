#pragma once

#ifndef _WIN64

#    include <poll.h>
#    include <unistd.h>

#    include <array>
#    include <utility>
#    include <vector>

#    include <engine/process/iprocess.hpp>
#    include <engine/process/line_reader.hpp>

namespace fastchess::engine::process {

// The read end of a pipe the engine writes to, which is owned by the Pipe.
class Stream {
   public:
    Stream() = default;

    Stream(int fd, LineReader reader) : fd_(fd), reader_(std::move(reader)) {}

    // -1 if there is nothing to read
    [[nodiscard]] int fd() const { return fd_; }

    [[nodiscard]] LineReader& lines() { return reader_; }

    // Moves what is in the pipe into the line reader, waits if there is nothing yet. Returns false at the end of the
    // pipe or if reading failed.
    [[nodiscard]] bool read() {
        const ssize_t bytes_read = ::read(fd_, buffer_.data(), buffer_.size());
        if (bytes_read <= 0) return false;

        reader_.append({buffer_.data(), static_cast<size_t>(bytes_read)});
        return true;
    }

    // Read what is already in the pipe without waiting for more, then keep a last line without a newline.
    void readRemaining(std::vector<Line>& lines, const IProcess::LineCallback& callback = {}) {
        pollfd pfd{fd_, POLLIN, 0};

        do {
            (void)reader_.takeLines(lines, "", callback);
        } while (poll(&pfd, 1, 0) > 0 && read());

        reader_.takePartial(lines);
    }

   private:
    // a negative fd is ignored by poll(), so a stream that was never set up has nothing to read
    int fd_ = -1;

    std::array<char, 4096> buffer_{};
    LineReader reader_;
};

}  // namespace fastchess::engine::process

#endif
