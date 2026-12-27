#pragma once

#include <fstream>
#include <istream>
#include <memory>
#include <string>

#include <core/helper.hpp>
#include <types/exception.hpp>

#ifdef USE_ZLIB
#    include <gzip/gzstream.h>
#endif

namespace fastchess::book {

// Opens an opening book, which is decompressed while reading if its name ends with .gz.
// Throws if the file can't be opened.
[[nodiscard]] inline std::unique_ptr<std::istream> openBookFile(const std::string& path) {
    if (str_utils::endsWith(path, ".gz")) {
#ifdef USE_ZLIB
        auto stream = std::make_unique<igzstream>(path.c_str());
        if (!stream->rdbuf()->is_open()) throw fastchess_exception::format("Failed to open file: {}", path);
        return stream;
#else
        throw fastchess_exception("Compressed book is provided but program wasn't compiled with zlib.");
#endif
    }

    auto stream = std::make_unique<std::ifstream>(path);
    if (!stream->is_open()) throw fastchess_exception::format("Failed to open file: {}", path);
    return stream;
}

}  // namespace fastchess::book
