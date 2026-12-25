#pragma once

// Hooks for a program that runs fastchess in its own process (a GUI, a test harness).
//
// fastchess itself never installs an observer: each hook is then one atomic load that finds nullptr. A program
// installs one with observer::set() before the tournament starts and removes it after the tournament has ended.
// The hooks are called on the game threads, several games at a time with -concurrency: the observer must be
// thread safe and return quickly, as the game waits for it.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <chess.hpp>

#include <types/match_data.hpp>

namespace fastchess::observer {

struct GameStart {
    std::size_t game_id  = 0;
    std::size_t round_id = 0;

    std::string white;
    std::string black;

    // The position before the opening moves, and the opening moves in UCI notation.
    std::string start_fen;
    std::vector<std::string> book_moves;

    // The clocks at the start in milliseconds, 0 when the side plays without a clock.
    int64_t white_time = 0;
    int64_t black_time = 0;
};

class GameObserver {
   public:
    virtual ~GameObserver() = default;

    // A game starts, before its engines are prepared.
    virtual void onGameStart(const GameStart&) {}

    // A legal move has been played. san is computed on the position before the move, the clocks are those after it
    // (0 for a side without a clock).
    virtual void onMove(std::size_t /*game_id*/, chess::Color /*mover*/, const MoveData& /*move*/,
                        const std::string& /*san*/, int64_t /*white_time_left*/, int64_t /*black_time_left*/) {}

    // The game is over, once per onGameStart. counted is false when the game was interrupted and is not scored.
    virtual void onGameEnd(std::size_t /*game_id*/, std::size_t /*round_id*/, const MatchData& /*data*/,
                           bool /*counted*/) {}
};

inline std::atomic<GameObserver*> g_observer{nullptr};

[[nodiscard]] inline GameObserver* get() noexcept { return g_observer.load(std::memory_order_acquire); }

inline void set(GameObserver* observer) noexcept { g_observer.store(observer, std::memory_order_release); }

}  // namespace fastchess::observer
