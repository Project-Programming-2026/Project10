#include "project10/io/config.hpp"
#include "project10/io/csv.hpp"
#include "project10/ratings/integrated.hpp"
#include "project10/simulation/integrated_matching.hpp"
#include "project10/simulation/matches.hpp"
#include "project10/simulation/win_probability.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace io = project10::io;
namespace rating = project10::ratings;
namespace simulation = project10::simulation;

constexpr double kDefaultExplorationProbability = 0.10;

int parseRunID(const char* argument) {
    const std::string text(argument);
    std::size_t end = 0;
    const int value = std::stoi(text, &end);
    if (end != text.size() || value < 0) {
        throw std::invalid_argument("runID は0以上の整数で指定してください");
    }
    return value;
}

double parseProbability(const char* argument) {
    const std::string text(argument);
    std::size_t end = 0;
    const double value = std::stod(text, &end);
    if (end != text.size() || !std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument("探索確率は0以上1以下で指定してください");
    }
    return value;
}

bool generate(
    int runID,
    double explorationProbability
) {
    // 設定および生成済みの潜在能力を読み込む。これらは勝敗生成専用で、
    // レート推定器・マッチング処理には潜在能力を渡さない。
    const auto config = io::loadConfig(runID, "runs");
    const fs::path runDir = fs::path("runs") / io::runDirectoryName(runID);

    if (config.numPlayers < 2 || config.numPlayers % 2 != 0 ||
        config.matchesPerPlayer <= 0 || config.ratingPeriodMatchesPerPlayer <= 0) {
        throw std::invalid_argument("プレイヤー数・試合数・履歴リセット間隔が不正です");
    }
    if (!std::isfinite(config.sideAdvantage) || config.sideAdvantage < 0.0 ||
        (!config.conditional && config.sideAdvantage != 0.0)) {
        throw std::invalid_argument("先手有利の設定が不正です");
    }

    // 出力先は対象runのディレクトリ直下に固定する。
    const fs::path matchesPath = runDir / "matches.csv";
    const fs::path conditionsPath = runDir / "conditions.csv";

    // 上書きの可能性がある場合は、計算を始める前に確認する。
    // 条件なしの実験では conditions.csv を出力しないため、確認対象から外す。
    if (fs::exists(matchesPath) || (config.conditional && fs::exists(conditionsPath))) {
        std::cout << "出力先に既存のファイルが存在します。\n"
                  << "上書きすると、既存の予測結果や評価結果との整合性が失われる可能性があります。\n"
                  << "上書きしますか？ [y/N]：" << std::flush;

        std::string answer;
        if (!std::getline(std::cin, answer) || answer != "y") {
            std::cout << "作業を中止しました。既存のファイルは変更していません。\n";
            return false;
        }
    }

    io::validatePlayersCsv((runDir / config.playersFile).string(), config.numPlayers);
    const std::vector<double> parameters = io::readLatentParametersCsv(
        (runDir / config.latentParametersFile).string(), config.numPlayers);
    // 試合生成側と同じ勝率モデルの入力検証を初めに行う。
    simulation::winProbability(0.0, 0.0, config.winModel,
                               config.sideAdvantage, 1);

    // 統合レーティングの初期設定。条件なしの場合は先手効果を隠し、
    // 条件ありの場合は先手効果を同時推定する（暫定的なモデル設定）。
    rating::RatingConfig ratingConfig;
    if (!config.conditional) {
        ratingConfig.mode = rating::SideMode::Hidden;
        ratingConfig.initial_side_mean = 0.0;
        ratingConfig.initial_side_variance = 0.0;
    }
    rating::IntegratedRating model(config.numPlayers, ratingConfig);

    std::mt19937_64 matchingRng(config.matchingSeed);
    std::mt19937_64 resultRng(config.resultSeed);
    std::mt19937_64 conditionRng(config.conditionSeed);
    std::bernoulli_distribution firstSide(0.5);
    simulation::PairHistory history;

    std::vector<Match> matches;
    const auto matchesPerRound = static_cast<std::size_t>(config.numPlayers / 2);
    matches.reserve(matchesPerRound * static_cast<std::size_t>(config.matchesPerPlayer));

    for (int round = 0; round < config.matchesPerPlayer; ++round) {
        // レート更新とは無関係に、履歴だけを指定ラウンド数ごとに消去する。
        if (round % config.ratingPeriodMatchesPerPlayer == 0) {
            history.clear();
        }

        // selectHybridPairs が履歴の確認と今回のペア登録を行う。
        // 先手効果は毎ラウンドの最新推定値を参照する。
        // 先後はまだ確定していないため、マッチング側が両条件で平均する。
        const auto side = model.side();
        const simulation::MatchingContext matchingContext{
            ratingConfig.slope, ratingConfig.mode, side.mean, side.variance
        };
        const auto pairs = simulation::selectHybridPairs(
            model.players(), explorationProbability, matchingRng, history,
            matchingContext);
        if (pairs.size() != matchesPerRound) {
            throw std::logic_error("対戦ペア数が不正です");
        }

        for (const auto& [a, b] : pairs) {
            // 先手・後手と勝敗はマッチング用乱数とは独立して決定する。
            const int condition = config.conditional
                ? (firstSide(conditionRng) ? 1 : -1)
                : 1;
            const double p = simulation::winProbability(
                parameters.at(static_cast<std::size_t>(a)),
                parameters.at(static_cast<std::size_t>(b)),
                config.winModel, config.sideAdvantage, condition);
            std::bernoulli_distribution outcome(p);
            const int resultA = outcome(resultRng) ? 1 : 0;

            // レート更新は1試合ごと。期間の概念を適用しない。
            const rating::Fixture fixture{
                a, b, config.conditional ? condition : 0
            };
            model.observe(fixture, resultA);

            // CSVのperiod_idだけは既存の実験データ形式と揃える。
            matches.push_back({
                static_cast<std::uint64_t>(matches.size()),
                round / config.ratingPeriodMatchesPerPlayer,
                a, b, resultA, condition
            });
        }
    }

    // 確認済みのrun直下へ出力する。
    writeMatches(matches, matchesPath.string());
    if (config.conditional) {
        io::writeConditions(matches, conditionsPath.string());
    }

    std::cout << "生成完了: " << matches.size() << "試合 / "
              << config.matchesPerPlayer << "ラウンド\n"
              << "対戦表: " << matchesPath.string() << '\n';
    if (config.conditional) {
        std::cout << "先後情報: " << conditionsPath.string() << '\n';
    }
    return true;
}
} // 匿名名前空間

int main(int argc, char* argv[]) {
    if (argc < 2 || argc > 3) {
        std::cerr << "使用方法: project10_integrated_matching_cli <runID> "
                     "[explorationProbability=0.10]\n";
        return 1;
    }
    try {
        const int runID = parseRunID(argv[1]);
        const double p = argc >= 3 ? parseProbability(argv[2])
                                   : kDefaultExplorationProbability;
        return generate(runID, p) ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << "統合マッチング生成エラー: " << e.what() << '\n';
        return 1;
    }
}
