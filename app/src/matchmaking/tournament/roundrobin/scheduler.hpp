#pragma once

#include <core/config/config.hpp>
#include <game/book/opening_book.hpp>
#include <matchmaking/tournament/schedule/base_scheduler.hpp>

namespace fastchess {

/**
 * Generate matches for a round-robin tournament.
 * Everytime a new match is required the next() function is called.
 */
class RoundRobinScheduler : public TournamentSchedulerBase {
   public:
    RoundRobinScheduler(book::OpeningBook* opening_book, std::size_t players, std::size_t rounds, std::size_t games,
                        std::size_t played_games = 0)
        : TournamentSchedulerBase(opening_book, players, rounds, games, played_games) {}

    // The number of pairings in each round
    static std::size_t pairings(std::size_t players) { return players * (players - 1) / 2; }

    std::size_t total() const override { return pairings(n_players) * n_rounds * n_games_per_round; }

   protected:
    std::size_t getPlayer1Limit() const override { return n_players - 1; }
};

}  // namespace fastchess
