#include <core/globals/globals.hpp>
#include <core/observer.hpp>
#include <matchmaking/tournament/tournament_manager.hpp>

#include <cstdio>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <doctest/doctest.hpp>

using namespace fastchess;

namespace {

class Recorder : public observer::GameObserver {
   public:
    struct Game {
        observer::GameStart start;
        std::vector<std::string> moves;
        std::vector<std::string> sans;
        std::vector<chess::Color> movers;
        int ends                 = 0;
        bool counted             = false;
        std::size_t plies_at_end = 0;
    };

    void onGameStart(const observer::GameStart& info) override {
        std::lock_guard<std::mutex> lock(mutex);
        games[info.game_id].start = info;
        ++starts;
    }

    void onMove(std::size_t game_id, chess::Color mover, const MoveData& move, const std::string& san,
                int64_t white_time_left, int64_t black_time_left) override {
        std::lock_guard<std::mutex> lock(mutex);
        auto& game = games[game_id];
        game.moves.push_back(move.move);
        game.sans.push_back(san);
        game.movers.push_back(mover);
        if (white_time_left <= 0 || black_time_left <= 0) ++bad_clocks;
    }

    void onGameEnd(std::size_t game_id, std::size_t, const MatchData& data, bool counted) override {
        std::lock_guard<std::mutex> lock(mutex);
        auto& game = games[game_id];
        ++game.ends;
        game.counted      = counted;
        game.plies_at_end = data.moves.size();
    }

    std::mutex mutex;
    std::map<std::size_t, Game> games;
    int starts     = 0;
    int bad_clocks = 0;
};

}  // namespace

TEST_SUITE("Observer") {
    TEST_CASE("An observer sees each game start, its moves and its end") {
        const std::string config_file = "tmp_observer_test_config.json";

        const auto args = cli::Args{"fastchess",
                                    "-engine",
                                    "cmd=app/tests/mock/engine/random_mover",
                                    "name=random_1",
                                    "-engine",
                                    "cmd=app/tests/mock/engine/random_mover",
                                    "name=random_2",
                                    "-each",
                                    "tc=10+0.1",
                                    "-rounds",
                                    "1",
                                    "-games",
                                    "2",
                                    "-maxmoves",
                                    "10",
                                    "-concurrency",
                                    "1",
                                    "-config",
                                    "outname=" + config_file};

        const bool stop_backup = atomic::stop;

        Recorder recorder;
        observer::set(&recorder);

        {
            TournamentManager tm;
            tm.start(args);
        }

        observer::set(nullptr);
        std::remove(config_file.c_str());

        // ~TournamentManager modifies atomic::stop which pollutes the global state for subsequent tests.
        atomic::stop = stop_backup;

        CHECK(recorder.starts == 2);
        REQUIRE(recorder.games.size() == 2);
        CHECK(recorder.bad_clocks == 0);

        for (const auto& entry : recorder.games) {
            const auto game_id = entry.first;
            const auto& game   = entry.second;
            CAPTURE(game_id);

            CHECK(game.start.game_id == game_id);
            // tc=10+0.1: the clock a game starts with counts the first increment
            CHECK(game.start.white_time >= 10000);
            CHECK(game.start.black_time == game.start.white_time);
            CHECK(game.ends == 1);
            CHECK(game.counted);

            // the moves seen are the moves of the game after its opening, and their SAN is the SAN of the move
            CHECK(game.plies_at_end == game.start.book_moves.size() + game.moves.size());
            REQUIRE_FALSE(game.moves.empty());

            chess::Board board(game.start.start_fen);
            for (const auto& move : game.start.book_moves) board.makeMove(chess::uci::uciToMove(board, move));

            for (std::size_t i = 0; i < game.moves.size(); ++i) {
                const auto move = chess::uci::uciToMove(board, game.moves[i]);
                CHECK(game.movers[i] == board.sideToMove());
                CHECK(game.sans[i] == chess::uci::moveToSan(board, move));
                board.makeMove(move);
            }
        }

        // the two games of the pair swap colors
        CHECK(recorder.games.begin()->second.start.white == std::next(recorder.games.begin())->second.start.black);
    }
}
