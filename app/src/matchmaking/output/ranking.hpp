#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

#include <core/config/config.hpp>
#include <matchmaking/elo/elo.hpp>
#include <matchmaking/elo/elo_pentanomial.hpp>
#include <matchmaking/elo/elo_wdl.hpp>
#include <matchmaking/scoreboard.hpp>
#include <matchmaking/stats.hpp>
#include <types/engine_config.hpp>

namespace fastchess {

struct RankedEngine {
    const EngineConfiguration* config;
    std::unique_ptr<elo::EloBase> elo;
    Stats stats;
};

[[nodiscard]] inline std::unique_ptr<elo::EloBase> createElo(const Stats& stats, bool report_penta) {
    if (report_penta) return std::make_unique<elo::EloPentanomial>(stats);

    return std::make_unique<elo::EloWDL>(stats);
}

// All engines of the tournament, the one with the highest elo first.
[[nodiscard]] inline std::vector<RankedEngine> rankEngines(ScoreBoard& scoreboard, bool report_penta) {
    std::vector<RankedEngine> ranking;

    for (const auto& config : *config::EngineConfigs) {
        const auto stats = scoreboard.getAllStats(config.name);
        ranking.push_back({&config, createElo(stats, report_penta), stats});
    }

    std::sort(ranking.begin(), ranking.end(), [](const auto& a, const auto& b) {
        const double a_elo = a.elo->diff();
        const double b_elo = b.elo->diff();
        return (!std::isnan(a_elo) && std::isnan(b_elo)) || a_elo > b_elo;
    });

    return ranking;
}

// The width of the name column in a table of the engines.
[[nodiscard]] inline std::size_t nameColumnWidth(const std::vector<RankedEngine>& ranking) {
    std::size_t width = 25;
    for (const auto& engine : ranking) width = std::max(width, engine.config->name.length());
    return width;
}

}  // namespace fastchess
