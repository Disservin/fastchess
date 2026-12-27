#pragma once

#ifdef _WIN64

#    include <array>
#    include <utility>

#    include <windows.h>

#    include <core/logger/logger.hpp>
#    include <engine/process/line_reader.hpp>

namespace fastchess::engine::process {

// The read end of a pipe the engine writes to.
//
// One read is kept pending, also between calls: waiting for output costs a ReadFile and a wait, nothing has to be set
// up or cancelled for each read.
class Stream {
   public:
    enum class Status { DATA, PENDING, END, ERR };

    Stream() = default;
    ~Stream() { close(); }

    Stream(const Stream&)            = delete;
    Stream& operator=(const Stream&) = delete;

    // Takes ownership of the handle, which has to be opened for overlapped I/O.
    [[nodiscard]] bool open(HANDLE pipe, LineReader reader) {
        close();

        pipe_              = pipe;
        overlapped_        = {};
        overlapped_.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        reader_            = std::move(reader);

        return overlapped_.hEvent != NULL;
    }

    void close() {
        // Windows writes to buffer_ and overlapped_ until the read has ended
        if (pending_) {
            DWORD bytes_read = 0;
            CancelIoEx(pipe_, &overlapped_);
            GetOverlappedResult(pipe_, &overlapped_, &bytes_read, TRUE);
            pending_ = false;
        }

        if (pipe_) CloseHandle(pipe_);
        if (overlapped_.hEvent) CloseHandle(overlapped_.hEvent);

        pipe_              = NULL;
        overlapped_.hEvent = NULL;
    }

    // Moves what is in the pipe into the line reader, without waiting. If there is nothing yet, event() is signaled
    // once read() is worth calling again.
    [[nodiscard]] Status read() {
        DWORD bytes_read = 0;

        if (pending_) {
            if (!HasOverlappedIoCompleted(&overlapped_)) return Status::PENDING;

            pending_ = false;

            if (GetOverlappedResult(pipe_, &overlapped_, &bytes_read, FALSE)) return append(bytes_read);

            // The read is cancelled when the thread that started it exits, nothing was read then: start another one.
            if (GetLastError() != ERROR_OPERATION_ABORTED) return failed();
        }

        if (ReadFile(pipe_, buffer_.data(), static_cast<DWORD>(buffer_.size()), &bytes_read, &overlapped_)) {
            return append(bytes_read);
        }

        if (GetLastError() != ERROR_IO_PENDING) return failed();

        pending_ = true;
        return Status::PENDING;
    }

    [[nodiscard]] bool isOpen() const { return pipe_ != NULL; }

    [[nodiscard]] HANDLE event() const { return overlapped_.hEvent; }

    [[nodiscard]] LineReader& lines() { return reader_; }

   private:
    [[nodiscard]] Status append(DWORD bytes_read) {
        reader_.append({buffer_.data(), bytes_read});
        return Status::DATA;
    }

    [[nodiscard]] static Status failed() {
        const DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE) return Status::END;

        LOG_FATAL_THREAD("Failed to read from pipe (error {})", error);
        return Status::ERR;
    }

    HANDLE pipe_ = NULL;
    OVERLAPPED overlapped_{};
    bool pending_ = false;

    std::array<char, 4096> buffer_;
    LineReader reader_;
};

}  // namespace fastchess::engine::process

#endif
