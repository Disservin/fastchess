#pragma once

#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <core/config/config.hpp>
#include <engine/uci_engine.hpp>

#include <fmt/include/fmt/format.h>

namespace fastchess::engine {

inline bool isValidInfoLine(const std::string& infoLine) {
    std::istringstream iss(infoLine);
    std::string token;

    if (!(iss >> token) || token != "info") {
        std::cerr << fmt::format("\r\nInvalid info line format: {}\n", infoLine) << std::flush;
        return false;
    }

    while (iss >> token) {
        if (token == "time" || token == "nps" || token == "score") {
            if (!(iss >> token)) {
                std::cerr << fmt::format("\r\nNo value after token: {}\n", token) << std::flush;
                return false;
            }

            if (token.find('.') != std::string::npos) {
                std::cerr << fmt::format("\r\nTime/NPS/Score value is not an integer: {}\n", token) << std::flush;
                return false;
            }
        }
    }

    return true;
}

inline bool compliant(int argc, char const* argv[]) {
    config::TournamentConfig = std::make_unique<config::Tournament>(config::Tournament{});

    int step = 0;

    EngineConfiguration config;
    config.cmd  = argv[2];
    config.args = argc > 3 ? std::string(argv[3]) : "";

    UciEngine uci_engine(config, false);

    auto executeStep = [&step, &uci_engine](const std::string& description, const std::function<bool()>& action) {
        step++;

        std::cout << fmt::format("Step {}: {}...", step, description) << std::flush;

        if (!action()) {
            std::cerr << fmt::format("\r\033[1;31m Failed\033[0m Step {}: {}\n", step, description) << std::flush;

            std::cerr << "\033[1;33m Your engine's stdout output was:\033[0m" << std::endl;
            for (const auto& line : uci_engine.getStdoutLines())
                std::cerr << fmt::format(" {}\n", line->line) << std::flush;

            if (uci_engine.getStderrLines().size()) {
                std::cerr << "\033[1;33m Your engine's stderr output was:\033[0m" << std::endl;
                for (const auto& line : uci_engine.getStderrLines())
                    std::cerr << fmt::format(" {}\n", line->line) << std::flush;
            }

            return false;
        }

        std::cout << fmt::format("\r\033[1;32m Passed\033[0m Step {}: {}\n", step, description) << std::flush;

        return true;
    };

    using Action = std::function<bool()>;

    const Action is_ready    = [&] { return uci_engine.isready().code == process::Status::OK; };
    const Action new_game    = [&] { return uci_engine.ucinewgame(); };
    const Action search_ends = [&] { return uci_engine.readEngine("bestmove").code == process::Status::OK; };
    const Action has_move    = [&] { return search_ends() && uci_engine.bestmove() != std::nullopt; };
    const Action has_info    = [&] { return !uci_engine.lastInfoLine().empty(); };
    const Action valid_info  = [&] { return isValidInfoLine(uci_engine.lastInfoLine()); };
    const Action has_score   = [&] { return str_utils::contains(uci_engine.lastInfoLine(), "score"); };

    const auto send = [&](const std::string& command) -> Action {
        return [&uci_engine, command] { return uci_engine.writeEngine(command); };
    };

    std::vector<std::pair<std::string, Action>> steps;

    // search the current position and check the output of the engine
    const auto add_search = [&](const std::string& go) {
        steps.emplace_back("Send " + go, send(go));
        steps.emplace_back("Read bestmove after " + go, search_ends);
        steps.emplace_back("Check if engine prints an info line after " + go, has_info);
        steps.emplace_back("Verify info line format is valid after " + go, valid_info);
        steps.emplace_back("Check if engine prints an info line with the score after " + go, has_score);
    };

    // search a position of a game
    const auto add_game_move = [&](const std::string& position) {
        steps.emplace_back("Set position to " + position, send("position " + position));
        steps.emplace_back("Send go wtime 100 btime 100", send("go wtime 100 btime 100"));
        steps.emplace_back("Read bestmove after position " + position, has_move);
        steps.emplace_back("Verify info line format is valid after position " + position, valid_info);
    };

    steps.emplace_back("Start the engine", [&] { return uci_engine.start(/*cpus*/ std::nullopt).has_value(); });
    steps.emplace_back("Check if engine is ready", is_ready);
    steps.emplace_back("Check id name", [&] { return uci_engine.idName().has_value(); });
    steps.emplace_back("Check id author", [&] { return uci_engine.idAuthor().has_value(); });
    steps.emplace_back("Send ucinewgame", new_game);
    steps.emplace_back("Set position to startpos", send("position startpos"));
    steps.emplace_back("Check if engine is ready after startpos", is_ready);
    steps.emplace_back("Set position to fen",
                       send("position fen 3r2k1/p5n1/1pq1p2p/2p3p1/2P1P1n1/1P1P2pP/PN1Q2K1/5R2 w - - 0 27"));
    steps.emplace_back("Check if engine is ready after fen", is_ready);
    add_search("go wtime 100");

    steps.emplace_back("Set position to black to move",
                       send("position fen rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1"));
    add_search("go btime 100");
    add_search("go wtime 100 winc 100 btime 100 binc 100");
    add_search("go btime 100 binc 100 wtime 100 winc 100");

    // Simulate a game
    steps.emplace_back("Send ucinewgame", new_game);
    add_game_move("startpos");
    add_game_move("startpos moves e2e4 e7e5");

    for (const auto& [description, action] : steps) {
        if (!executeStep(description, action)) {
            return false;
        }
    }

    std::cout << "Engine passed all compliance checks." << std::endl;

    return true;
}

}  // namespace fastchess::engine
