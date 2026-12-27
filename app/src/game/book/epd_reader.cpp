#include <game/book/epd_reader.hpp>

#include <istream>
#include <string>
#include <vector>

#include <chess.hpp>

#include <core/logger/logger.hpp>
#include <core/memory/heap_str.hpp>
#include <game/book/book_file.hpp>
#include <game/book/opening.hpp>
#include <types/exception.hpp>

namespace {
std::istream& safeGetline(std::istream& is, std::string& t) {
    t.clear();

    // The characters in the stream are read one-by-one using a std::streambuf.
    // That is faster than reading them one-by-one using the std::istream.
    // Code that uses streambuf this way must be guarded by a sentry object.
    // The sentry object performs various tasks,
    // such as thread synchronization and updating the stream state.

    std::istream::sentry se(is, true);
    std::streambuf* sb = is.rdbuf();

    for (;;) {
        int c = sb->sbumpc();
        switch (c) {
            case '\n':
                return is;
            case '\r':
                if (sb->sgetc() == '\n') sb->sbumpc();
                return is;
            case std::streambuf::traits_type::eof():
                // Also handle the case when the last line has no line ending
                if (t.empty()) is.setstate(std::ios::eofbit);
                return is;
            default:
                t += (char)c;
        }
    }
}
}  // namespace

namespace fastchess::book {

EpdReader::EpdReader(const std::string& epd_file_path) : epd_file_(epd_file_path) {
    const auto input_stream = openBookFile(epd_file_path);

    // a line with a position that can't be played is left out
    chess::Board board;

    std::string line;
    while (safeGetline(*input_stream, line)) {
        if (line.empty()) continue;

        if (!setPlayablePosition(board, line)) {
            LOG_WARN("Invalid FEN or EPD in opening book, line left out: {}", line);
            skipped_++;
            continue;
        }

        openings_.emplace_back(util::heap_string(line));
    }

    if (skipped_ > 0) {
        Logger::print<Logger::Level::WARN>("Warning; Skipped {} opening(s) with an invalid FEN or EPD in file: {}",
                                           skipped_, epd_file_path);
    }

    if (openings_.empty()) {
        throw fastchess_exception::format("No openings found in file: {}", epd_file_path);
    }
}

}  // namespace fastchess::book
