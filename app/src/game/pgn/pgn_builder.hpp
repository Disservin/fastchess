#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <chess.hpp>

#include <matchmaking/match/match.hpp>

#include <types/tournament.hpp>

#include <game/pgn/openings_data.hpp>
#include <game/pgn/pgn_gen.hpp>

#include <fmt/include/fmt/format.h>

namespace fastchess::pgn {

class PgnBuilder {
   public:
    // game_id adds a [GameId] tag, used to link -events games to their PGN entry
    PgnBuilder(const config::Pgn& pgn_config, const MatchData& match, std::size_t round_id,
               std::optional<std::size_t> game_id = std::nullopt);

    // Get the newly created pgn
    [[nodiscard]] std::string get() const noexcept { return fmt::format("{}\n\n", pgn_generator_.generate()); }

    static constexpr int LINE_LENGTH = 80;

    [[nodiscard]] static std::string convertMatchTermination(const MatchTermination& res) noexcept;

    [[nodiscard]] static std::string getResultFromWhiteMatch(const MatchData::PlayerInfo& white) noexcept;

   private:
    // Converts a UCI move to either SAN, LAN or keeps it as UCI
    [[nodiscard]] std::string moveNotation(chess::Board& board, const std::string& move) const noexcept;

    // illegal_move is the illegal move following this one, or nullptr if there is none
    std::string createComment(const MoveData& move, const MoveData* illegal_move, bool last) noexcept;

    std::optional<Opening> getOpeningClassification(bool is_frc_variant) const;

    // Adds a comment to the pgn. The comment is formatted as {first, args}
    template <typename First, typename... Args>
    [[nodiscard]] static std::string addComment(First&& first, Args&&... args) {
        std::string result = fmt::format("{}", std::forward<First>(first));
        ((result += std::string(args).empty() ? "" : fmt::format(", {}", std::forward<Args>(args))), ...);
        return result;
    }

    // Formats a time in milliseconds to seconds with 3 decimals
    [[nodiscard]] static std::string formatTime(int64_t millis) { return fmt::format("{:.3f}s", millis / 1000.0); }

    const config::Pgn& pgn_config_;
    const MatchData& match_;

    PGNGenerator pgn_generator_;
};

}  // namespace fastchess::pgn
