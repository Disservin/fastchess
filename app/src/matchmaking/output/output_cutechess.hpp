#pragma once

#include <iostream>
#include <string>

#include <core/logger/logger.hpp>
#include <matchmaking/elo/elo_wdl.hpp>
#include <matchmaking/output/output.hpp>
#include <matchmaking/output/ranking.hpp>

namespace fastchess {

class Cutechess : public IOutput {
   public:
    void printInterval(const SPRT& sprt, const Stats& stats, const std::string& first, const std::string& second,
                       const engines& engines, const std::string& book, ScoreBoard& scoreboard) override {
        std::cout                                                         //
            << printElo(stats, first, second, engines, book, scoreboard)  //
            << printSprt(sprt, stats)                                     //
            << std::flush;
    };

    void printResult(const Stats& stats, const std::string& first, const std::string& second) override {
        const elo::EloWDL elo(stats);

        std::cout << fmt::format("Score of {} vs {}: {} - {} - {}  [{:.3f}] {}\n", first, second, stats.wins,
                                 stats.losses, stats.draws, elo.getScore(), stats.wins + stats.losses + stats.draws)
                  << std::flush;
    }

    std::string printElo(const Stats& stats, const std::string&, const std::string&, const engines&, const std::string&,
                         ScoreBoard& scoreboard) override {
        if (config::EngineConfigs->size() == 2) {
            const elo::EloWDL elo(stats);

            return fmt::format("Elo difference: {}, LOS: {}, DrawRatio: {:.2f} %\n", elo.getElo(), elo.los(),
                               stats.drawRatio());
        }

        const auto ranking         = rankEngines(scoreboard, false);
        const auto max_name_length = nameColumnWidth(ranking);

        int rank = 0;

        std::string out = fmt::format("{:<4} {:<{}} {:>10} {:>10} {:>10} {:>10} {:>10} {:>10} {:>10}\n", "Rank", "Name",
                                      max_name_length, "Elo", "+/-", "nElo", "+/-", "Games", "Score", "Draw");

        for (const auto& [ec, elo, stats] : ranking) {
            out += fmt::format("{:>4} {:<{}} {:>10.2f} {:>10.2f} {:>10.2f} {:>10.2f} {:>10} {:>9.1f}% {:>9.1f}%\n",
                               ++rank, ec->name, max_name_length, elo->diff(), elo->error(), elo->nEloDiff(),
                               elo->nEloError(), stats.sum(), stats.pointsRatio(), stats.drawRatio());
        }

        return out;
    }

    std::string printSprt(const SPRT& sprt, const Stats& stats) override {
        if (sprt.isEnabled()) {
            double lowerBound = sprt.getLowerBound();
            double upperBound = sprt.getUpperBound();
            double llr        = sprt.getLLR(stats, false);
            double percentage = llr < 0 ? llr / lowerBound * 100 : llr / upperBound * 100;

            std::string result;
            if (llr >= upperBound) {
                result = " - H1 was accepted";
            } else if (llr < lowerBound) {
                result = " - H0 was accepted";
            }

            return fmt::format("SPRT: llr {:.2f} ({:.1f}%), lbound {:.2f}, ubound {:.2f}{}\n", llr, percentage,
                               lowerBound, upperBound, result);
        }

        return "";
    };

    void endTournament(std::string_view /*terminationMessage*/ = "") override {
        std::cout << "Tournament finished" << std::endl;
    }

    OutputType getType() const override { return OutputType::CUTECHESS; }
};

}  // namespace fastchess
