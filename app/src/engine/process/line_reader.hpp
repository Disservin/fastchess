#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <core/logger/logger.hpp>
#include <core/time/time.hpp>
#include <engine/process/iprocess.hpp>
#include <engine/process/line_buffer.hpp>

namespace fastchess::engine::process {

// Turns the bytes read from one of the engine's outputs into lines, and logs them.
class LineReader {
   public:
    LineReader() = default;

    // Lines are logged with the id of log_thread, or of the thread that reads them if there is none.
    LineReader(Standard type, std::string log_name, bool realtime_logging,
               std::optional<std::thread::id> log_thread = std::nullopt)
        : type_(type),
          log_name_(std::move(log_name)),
          realtime_logging_(realtime_logging),
          log_thread_(std::move(log_thread)) {
        line_.reserve(300);
    }

    void append(std::string_view bytes) { buffer_.append(bytes); }

    // Takes the complete lines, up to the first one starting with searchword. Returns true if it was found, the lines
    // after it stay for the next call. The callback is called for each line.
    [[nodiscard]] bool takeLines(std::vector<Line>& lines, std::string_view searchword,
                                 const IProcess::LineCallback& callback) {
        while (buffer_.next(line_)) {
            addLine(lines);

            if (callback) callback(line_);

            if (!searchword.empty() && line_.rfind(searchword, 0) == 0) return true;
        }

        return false;
    }

    // Takes all complete lines.
    void takeLines(std::vector<Line>& lines) {
        while (buffer_.next(line_)) addLine(lines);
    }

    // Takes a last line without a newline, call it once there are no complete lines left. Returns false if there is
    // none.
    bool takePartial(std::vector<Line>& lines) {
        if (!buffer_.takePartial(line_)) return false;

        addLine(lines);
        return true;
    }

    // Drops an incomplete last line, complete lines are kept.
    void dropPartial() { buffer_.dropPartial(); }

   private:
    void addLine(std::vector<Line>& lines) const {
        const auto timestamp = Logger::should_log_ ? time::datetime_precise() : "";

        lines.emplace_back(Line{line_, timestamp, type_});

        if (realtime_logging_) {
            Logger::readFromEngine(line_, timestamp, log_name_, type_ == Standard::ERR,
                                   log_thread_.value_or(std::this_thread::get_id()));
        }
    }

    Standard type_ = Standard::OUTPUT;
    std::string log_name_;
    bool realtime_logging_ = false;
    std::optional<std::thread::id> log_thread_;

    // What was read from the engine and not taken out yet
    LineBuffer buffer_{"\r\n"};
    // The line taken out of the buffer last, avoids reallocations
    std::string line_;
};

}  // namespace fastchess::engine::process
