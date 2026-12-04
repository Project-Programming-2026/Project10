// 全履歴推定の単体テスト。実装のニュートン更新とは別の方法（二分法・最適性の条件）で
// 推定値を確かめ、試合順・記録の向き・評価時点・入力検証を確認する。

#include "project10/ratings/whole_history.hpp"

#include "project10/simulation/latent_parameters.hpp"
#include "project10/simulation/matches.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using project10::ratings::WholeHistoryEstimate;
using project10::ratings::WholeHistoryEstimator;

constexpr double scaleFactor = 173.7178;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

template <typename Action>
void rejects(Action action) {
  try {
    action();
  } catch (const std::invalid_argument&) {
    return;
  }
  throw std::runtime_error("std::invalid_argument was not thrown");
}

double logistic(double x) {
  return 1.0 / (1.0 + std::exp(-x));
}

std::vector<WholeHistoryEstimate> fit(int numPlayers, double priorRD, const std::vector<Match>& matches) {
  WholeHistoryEstimator estimator(numPlayers, priorRD);
  estimator.addMatches(matches);
  return estimator.refit();
}

void testNoGames() {
  for (const auto& estimate : fit(3, 210.0, {})) {
    require(estimate.rating == 1500.0 && estimate.ratingDeviation == 210.0,
            "Without games, every player must keep the prior");
  }
}

void testTwoPlayers() {
  // Aが1回勝つ。対称性から、Glicko-2尺度でA = m、B = −mとなり、
  // mは 1 − σ(2m) = m / φ0² を満たす。二分法で独立に解いて照合する。
  constexpr double priorRD = 210.0;
  const double priorPrecision = std::pow(scaleFactor / priorRD, 2);
  double low = 0.0;
  double high = 10.0;
  for (int i = 0; i < 200; i++) {
    const double middle = 0.5 * (low + high);
    (1.0 - logistic(2.0 * middle) - middle * priorPrecision > 0.0 ? low : high) = middle;
  }
  const double m = 0.5 * (low + high);
  const double expected = logistic(2.0 * m);
  const double rd = scaleFactor / std::sqrt(priorPrecision + expected * (1.0 - expected));
  const auto estimates = fit(2, priorRD, {{0, 0, 0, 1, 1}});
  require(std::abs(estimates[0].rating - (1500.0 + scaleFactor * m)) < 1e-6 &&
          std::abs(estimates[1].rating - (1500.0 - scaleFactor * m)) < 1e-6,
          "Two-player ratings differ from the bisection solution");
  require(std::abs(estimates[0].ratingDeviation - rd) < 1e-6 &&
          std::abs(estimates[1].ratingDeviation - rd) < 1e-6,
          "Two-player RD differs from the Hessian formula");
}

// 事後最頻値では、各人の対数事後確率の勾配が0になる。RDもその点のヘッセ行列から計算し直す。
void testOptimality() {
  constexpr int numPlayers = 10;
  constexpr double priorRD = 300.0;
  const double priorPrecision = std::pow(scaleFactor / priorRD, 2);
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 21);
  const auto matches = generateMatches(abilities, 20, 1, 1.0, 22, 23);
  const auto estimates = fit(numPlayers, priorRD, matches);
  for (int player = 0; player < numPlayers; player++) {
    const double rating = (estimates[player].rating - 1500.0) / scaleFactor;
    double gradient = -rating * priorPrecision;
    double information = priorPrecision;
    for (const Match& match : matches) {
      if (match.playerA != player && match.playerB != player) continue;
      const bool isA = match.playerA == player;
      const double opponent = (estimates[isA ? match.playerB : match.playerA].rating - 1500.0) / scaleFactor;
      const double expected = logistic(rating - opponent);
      gradient += (isA ? match.resultA : 1 - match.resultA) - expected;
      information += expected * (1.0 - expected);
    }
    require(std::abs(gradient) < 1e-8, "Gradient must vanish at the posterior mode");
    require(std::abs(estimates[player].ratingDeviation - scaleFactor / std::sqrt(information)) < 1e-6,
            "RD differs from the Hessian at the posterior mode");
  }
}

// 全履歴の推定は、試合の順序とA・Bの記録の向きに依存しない。
void testOrderAndDirection() {
  constexpr int numPlayers = 8;
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 31);
  const auto matches = generateMatches(abilities, 15, 1, 1.0, 32, 33);
  auto reordered = matches;
  std::mt19937_64 generator(34);
  std::shuffle(reordered.begin(), reordered.end(), generator);
  for (std::size_t i = 0; i < reordered.size(); i += 2) {
    std::swap(reordered[i].playerA, reordered[i].playerB);
    reordered[i].resultA = 1 - reordered[i].resultA;
  }
  const auto original = fit(numPlayers, 250.0, matches);
  const auto other = fit(numPlayers, 250.0, reordered);
  for (int player = 0; player < numPlayers; player++) {
    require(std::abs(original[player].rating - other[player].rating) < 1e-7 &&
            std::abs(original[player].ratingDeviation - other[player].ratingDeviation) < 1e-7,
            "Estimates depend on match order or direction");
  }
}

void testPriorAndExtremes() {
  const auto abilities = generateLatentParameters(6, 0.0, 1.0, 41);
  const auto matches = generateMatches(abilities, 10, 1, 1.0, 42, 43);
  // 事前分布が狭いほど、推定値は1500へ縮む。
  const auto spread = [](const std::vector<WholeHistoryEstimate>& estimates) {
    double largest = 0.0;
    for (const auto& estimate : estimates) largest = std::max(largest, std::abs(estimate.rating - 1500.0));
    return largest;
  };
  require(spread(fit(6, 1.0, matches)) < 0.1, "A narrow prior must keep ratings near 1500");
  require(spread(fit(6, 100.0, matches)) < spread(fit(6, 400.0, matches)),
          "A wider prior must allow a wider spread");
  // 全勝しても、事前分布により有限の値になる。
  std::vector<Match> allWins;
  for (int round = 0; round < 50; round++) {
    for (int opponent = 1; opponent < 4; opponent++) allWins.push_back({0, 0, 0, opponent, 1});
  }
  const auto estimates = fit(4, 350.0, allWins);
  require(std::isfinite(estimates[0].rating) && estimates[0].rating > estimates[1].rating,
          "A player with only wins must get a finite, higher rating");
}

void testCheckpoints() {
  constexpr int numPlayers = 6;
  constexpr int interval = 5;
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 51);
  const auto matches = generateMatches(abilities, 20, 10, 1.0, 52, 53);
  std::map<std::tuple<int, int, int>, double> predictions;
  project10::ratings::predictWholeHistoryAtCheckpoints(numPlayers, interval, matches, 210.0, {},
    [&predictions](int matchesPerPlayer, int playerA, int playerB, double probability) {
      require(predictions.insert({{matchesPerPlayer, playerA, playerB}, probability}).second,
              "Duplicate prediction");
    });
  require(predictions.size() == 4 * numPlayers * (numPlayers - 1) / 2, "Missing predictions");
  // 10試合時点の予測は、最初の10ラウンドだけを新しく推定した結果と一致する（前回の解から始めても同じ）。
  const std::vector<Match> firstTen(matches.begin(), matches.begin() + 10 * numPlayers / 2);
  const auto estimates = fit(numPlayers, 210.0, firstTen);
  for (int a = 0; a < numPlayers; a++) {
    for (int b = a + 1; b < numPlayers; b++) {
      const double expected = project10::ratings::calculateWholeHistoryWinProbability(estimates[a], estimates[b]);
      require(std::abs(predictions.at({10, a, b}) - expected) < 1e-9, "Checkpoint differs from a fresh fit");
      require(std::abs(expected + project10::ratings::calculateWholeHistoryWinProbability(
                estimates[b], estimates[a]) - 1.0) < 1e-12, "Swapped probabilities must sum to 1");
    }
  }
}

// 回数を決めた更新：Aが1回勝つ2人で、1回の更新を手計算と照合する。
// Aを先に更新し（Bは0のまま）、次にBを更新後のAに対して更新する。RDはその点のヘッセ行列から求める。
void testOneSweepByHand() {
  constexpr double priorRD = 210.0;
  const double priorPrecision = std::pow(scaleFactor / priorRD, 2);
  const double a = 0.5 / (priorPrecision + 0.25);
  const double b = -logistic(-a) / (priorPrecision + logistic(a) * logistic(-a));
  const double expected = logistic(a - b);
  const double rd = scaleFactor / std::sqrt(priorPrecision + expected * (1.0 - expected));
  WholeHistoryEstimator estimator(2, priorRD);
  estimator.addMatches({{0, 0, 0, 1, 1}});
  const auto estimates = estimator.refitWithSweeps(1);
  require(std::abs(estimates[0].rating - (1500.0 + scaleFactor * a)) < 1e-9 &&
          std::abs(estimates[1].rating - (1500.0 + scaleFactor * b)) < 1e-9,
          "One sweep differs from the hand calculation");
  require(std::abs(estimates[0].ratingDeviation - rd) < 1e-9 &&
          std::abs(estimates[1].ratingDeviation - rd) < 1e-9,
          "RD after one sweep differs from the Hessian formula");
}

// 回数を決めた更新は前回の解から続く（3回を2度 = 6回）。十分な回数でrefit()の解に一致する。
void testSweepsContinueAndConverge() {
  constexpr int numPlayers = 10;
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 71);
  const auto matches = generateMatches(abilities, 20, 1, 1.0, 72, 73);
  WholeHistoryEstimator twice(numPlayers, 250.0);
  WholeHistoryEstimator once(numPlayers, 250.0);
  twice.addMatches(matches);
  once.addMatches(matches);
  twice.refitWithSweeps(3);
  const auto split = twice.refitWithSweeps(3);
  const auto joined = once.refitWithSweeps(6);
  const auto converged = fit(numPlayers, 250.0, matches);
  const auto many = once.refitWithSweeps(2000);
  for (int player = 0; player < numPlayers; player++) {
    require(split[player].rating == joined[player].rating &&
            split[player].ratingDeviation == joined[player].ratingDeviation,
            "Sweeps must continue from the previous solution");
    require(std::abs(many[player].rating - converged[player].rating) < 1e-6 &&
            std::abs(many[player].ratingDeviation - converged[player].ratingDeviation) < 1e-6,
            "Many sweeps must reach the refit() solution");
  }
}

// 評価時点ごとに回数を決めて更新する予測（保持する評価時点の数も指定）は、評価時点の間ごとに試合を
// 追加してrefitWithSweepsを呼んだ結果と一致する。3時点あるので、古い試合の取り込みも通る。
void testCheckpointsWithOptions() {
  constexpr int numPlayers = 6;
  constexpr int interval = 5;
  constexpr int sweeps = 2;
  constexpr int kept = 1;
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 81);
  const auto matches = generateMatches(abilities, 15, 5, 1.0, 82, 83);
  std::map<std::tuple<int, int, int>, double> predictions;
  project10::ratings::WholeHistoryCheckpointOptions options;
  options.sweepsPerCheckpoint = sweeps;
  options.keptCheckpoints = kept;
  project10::ratings::predictWholeHistoryAtCheckpoints(numPlayers, interval, matches, 210.0, options,
    [&predictions](int matchesPerPlayer, int playerA, int playerB, double probability) {
      predictions[{matchesPerPlayer, playerA, playerB}] = probability;
    });
  require(predictions.size() == 3 * numPlayers * (numPlayers - 1) / 2, "Missing predictions");
  WholeHistoryEstimator estimator(numPlayers, 210.0, kept);
  const std::size_t perCheckpoint = interval * numPlayers / 2;
  for (int checkpoint = interval; checkpoint <= 15; checkpoint += interval) {
    const auto first = matches.begin() + static_cast<std::ptrdiff_t>((checkpoint / interval - 1) * perCheckpoint);
    estimator.addMatches({first, first + static_cast<std::ptrdiff_t>(perCheckpoint)});
    const auto estimates = estimator.refitWithSweeps(sweeps);
    for (int a = 0; a < numPlayers; a++) {
      for (int b = a + 1; b < numPlayers; b++) {
        require(predictions.at({checkpoint, a, b}) ==
                  project10::ratings::calculateWholeHistoryWinProbability(estimates[a], estimates[b]),
                "Checkpoint with options differs from the estimator");
      }
    }
  }
}

// 保持するまとまりの数を指定しても、取り込みが起きる前（と取り込んだ直後に返す値）は全試合を保持した場合と
// 同じ。保持数がまとまりの数以上なら、ずっと同じ。
void testWindowBeforeAbsorption() {
  constexpr int numPlayers = 8;
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 91);
  const auto matches = generateMatches(abilities, 12, 4, 1.0, 92, 93);
  const std::size_t perBatch = 4 * numPlayers / 2;
  WholeHistoryEstimator full(numPlayers, 210.0);
  WholeHistoryEstimator large(numPlayers, 210.0, 3);
  WholeHistoryEstimator small(numPlayers, 210.0, 1);
  for (std::size_t batch = 0; batch < 3; batch++) {
    const auto first = matches.begin() + static_cast<std::ptrdiff_t>(batch * perBatch);
    const std::vector<Match> games(first, first + static_cast<std::ptrdiff_t>(perBatch));
    full.addMatches(games);
    large.addMatches(games);
    small.addMatches(games);
    const auto expected = full.refitWithSweeps(2);
    const auto same = large.refitWithSweeps(2);
    const auto windowed = small.refitWithSweeps(2);
    for (int player = 0; player < numPlayers; player++) {
      require(same[player].rating == expected[player].rating &&
              same[player].ratingDeviation == expected[player].ratingDeviation,
              "A window covering all batches must equal the full history");
      // 1つだけ保持する場合、2つ目のまとまりまでは取り込む前の値を返すので一致し、3つ目から変わりうる。
      if (batch < 2) {
        require(windowed[player].rating == expected[player].rating &&
                windowed[player].ratingDeviation == expected[player].ratingDeviation,
                "A window must not change estimates before absorption");
      }
    }
  }
}

// 保持数1・各回1回の更新で、取り込みを2人の例の手計算と照合する。
// まとまり1：Aが勝つ。まとまり2：Bが勝つ（推定後にまとまり1を取り込む）。まとまり3：Aが勝つ。
void testWindowAbsorptionByHand() {
  constexpr double priorRD = 210.0;
  const double p = std::pow(scaleFactor / priorRD, 2);
  const auto info = [](double d) { return logistic(d) * (1.0 - logistic(d)); };
  // まとまり1の後（testOneSweepByHandと同じ）
  const double a1 = 0.5 / (p + 0.25);
  const double b1 = -logistic(-a1) / (p + info(a1));
  // まとまり2の後：2試合（Aの勝ちと負け）で1回ずつ更新する
  const double a2 = a1 + (-a1 * p + 1.0 - 2.0 * logistic(a1 - b1)) / (p + 2.0 * info(a1 - b1));
  const double b2 = b1 + (-b1 * p + 1.0 - 2.0 * logistic(b1 - a2)) / (p + 2.0 * info(b1 - a2));
  // まとまり1（Aの勝ち）を(a2, b2)の周りで取り込む
  const double h = info(a2 - b2);
  const double anchorA = (h * a2 + (1.0 - logistic(a2 - b2))) / (p + h);
  const double anchorB = (h * b2 - logistic(b2 - a2)) / (p + h);
  const double precision = p + h;
  // まとまり3の後：保持しているのはまとまり2・3（Aの負けと勝ち）
  const double a3 = a2 + (-(a2 - anchorA) * precision + 1.0 - 2.0 * logistic(a2 - b2)) /
                           (precision + 2.0 * info(a2 - b2));
  const double b3 = b2 + (-(b2 - anchorB) * precision + 1.0 - 2.0 * logistic(b2 - a3)) /
                           (precision + 2.0 * info(b2 - a3));
  const double rdA = scaleFactor / std::sqrt(precision + 2.0 * info(a3 - b3));
  const double rdB = scaleFactor / std::sqrt(precision + 2.0 * info(b3 - a3));

  WholeHistoryEstimator estimator(2, priorRD, 1);
  estimator.addMatches({{0, 0, 0, 1, 1}});
  estimator.refitWithSweeps(1);
  estimator.addMatches({{1, 1, 0, 1, 0}});
  estimator.refitWithSweeps(1);
  estimator.addMatches({{2, 2, 0, 1, 1}});
  const auto estimates = estimator.refitWithSweeps(1);
  require(std::abs(estimates[0].rating - (1500.0 + scaleFactor * a3)) < 1e-9 &&
          std::abs(estimates[1].rating - (1500.0 + scaleFactor * b3)) < 1e-9,
          "Windowed ratings differ from the hand calculation");
  require(std::abs(estimates[0].ratingDeviation - rdA) < 1e-9 &&
          std::abs(estimates[1].ratingDeviation - rdB) < 1e-9,
          "Windowed RD differs from the hand calculation");
}

// 全試合を保持するときは、同じ相手との試合を対戦数と勝数にまとめる。1試合ずつ足す別の実装と、
// 回数を決めた更新の途中の値・RDまで一致することを確かめる。同じ2人が何度も対戦し、
// 試合を2回に分けて追加する（まとまりをまたいで同じ相手の記録へ足す）履歴を使う。
void testAggregationMatchesPerGame() {
  constexpr int numPlayers = 6;
  constexpr int sweeps = 3;
  constexpr double priorRD = 210.0;
  const double priorPrecision = std::pow(scaleFactor / priorRD, 2);
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 101);
  const auto matches = generateMatches(abilities, 40, 1, 1.0, 102, 103);  // 15組が平均8回ずつ対戦する
  // 1試合ずつのGauss–Seidel法（Glicko-2尺度、初期値0）。
  std::vector<double> ratings(numPlayers, 0.0);
  const auto perGame = [&](int player) {
    double gradient = -ratings[player] * priorPrecision;
    double information = priorPrecision;
    for (const Match& match : matches) {
      if (match.playerA != player && match.playerB != player) continue;
      const bool isA = match.playerA == player;
      const double expected = logistic(ratings[player] - ratings[isA ? match.playerB : match.playerA]);
      gradient += (isA ? match.resultA : 1 - match.resultA) - expected;
      information += expected * (1.0 - expected);
    }
    return std::pair{gradient, information};
  };
  for (int sweep = 0; sweep < sweeps; sweep++) {
    for (int player = 0; player < numPlayers; player++) {
      const auto [gradient, information] = perGame(player);
      ratings[player] += gradient / information;
    }
  }
  WholeHistoryEstimator estimator(numPlayers, priorRD);
  const auto half = matches.begin() + static_cast<std::ptrdiff_t>(matches.size() / 2);
  estimator.addMatches({matches.begin(), half});
  estimator.addMatches({half, matches.end()});
  const auto estimates = estimator.refitWithSweeps(sweeps);
  for (int player = 0; player < numPlayers; player++) {
    const double rd = scaleFactor / std::sqrt(perGame(player).second);
    require(std::abs(estimates[player].rating - (1500.0 + scaleFactor * ratings[player])) < 1e-9 &&
            std::abs(estimates[player].ratingDeviation - rd) < 1e-9,
            "Aggregated records differ from the per-game calculation");
  }
}

// 固定ラグでも、取り込んだ試合を相手ごとの記録から引き、対戦数が0になった記録を消す。1試合ずつ持つ別の実装と、
// まとまりごとの推定値・RDが一致することを確かめる。保持数2・1ラウンドずつの追加で、記録を消した相手と再び対戦する。
void testWindowAggregationMatchesPerGame() {
  constexpr int numPlayers = 6;
  constexpr int kept = 2;
  constexpr int sweeps = 2;
  constexpr double priorRD = 210.0;
  const auto abilities = generateLatentParameters(numPlayers, 0.0, 1.0, 111);
  const auto matches = generateMatches(abilities, 12, 1, 1.0, 112, 113);
  struct PerGame {
    int opponent;
    int score;
    std::size_t batch;
  };
  std::vector<double> ratings(numPlayers, 0.0);
  std::vector<double> means(numPlayers, 0.0);
  std::vector<double> precisions(numPlayers, std::pow(scaleFactor / priorRD, 2));
  std::vector<std::vector<PerGame>> games(numPlayers);
  // 1人分の、保持している試合（onlyBatchを渡したらそのまとまりだけ）の勾配と情報量。
  const auto sums = [&](int player, std::optional<std::size_t> onlyBatch) {
    double gradient = 0.0;
    double information = 0.0;
    for (const PerGame& game : games[player]) {
      if (onlyBatch && game.batch != *onlyBatch) continue;
      const double expected = logistic(ratings[player] - ratings[game.opponent]);
      gradient += game.score - expected;
      information += expected * (1.0 - expected);
    }
    return std::pair{gradient, information};
  };
  WholeHistoryEstimator estimator(numPlayers, priorRD, kept);
  const std::size_t perBatch = numPlayers / 2;
  const std::size_t batches = matches.size() / perBatch;
  for (std::size_t batch = 0; batch < batches; batch++) {
    const auto first = matches.begin() + static_cast<std::ptrdiff_t>(batch * perBatch);
    const std::vector<Match> added(first, first + static_cast<std::ptrdiff_t>(perBatch));
    for (const Match& match : added) {
      games[match.playerA].push_back({match.playerB, match.resultA, batch});
      games[match.playerB].push_back({match.playerA, 1 - match.resultA, batch});
    }
    for (int sweep = 0; sweep < sweeps; sweep++) {
      for (int player = 0; player < numPlayers; player++) {
        const auto [gradient, information] = sums(player, std::nullopt);
        ratings[player] += (gradient - (ratings[player] - means[player]) * precisions[player]) /
                           (information + precisions[player]);
      }
    }
    estimator.addMatches(added);
    const auto estimates = estimator.refitWithSweeps(sweeps);
    for (int player = 0; player < numPlayers; player++) {
      const double rd = scaleFactor / std::sqrt(sums(player, std::nullopt).second + precisions[player]);
      require(std::abs(estimates[player].rating - (1500.0 + scaleFactor * ratings[player])) < 1e-9 &&
              std::abs(estimates[player].ratingDeviation - rd) < 1e-9,
              "Window with aggregated records differs from the per-game calculation");
    }
    if (batch + 1 > static_cast<std::size_t>(kept)) {  // 保持数を超えた最も古いまとまりを取り込む
      const std::size_t oldest = batch - kept;
      for (int player = 0; player < numPlayers; player++) {
        const auto [gradient, information] = sums(player, oldest);
        const double precision = precisions[player] + information;
        means[player] = (precisions[player] * means[player] + information * ratings[player] + gradient) / precision;
        precisions[player] = precision;
        auto& list = games[player];
        list.erase(std::remove_if(list.begin(), list.end(), [oldest](const PerGame& game) {
          return game.batch == oldest;
        }), list.end());
      }
    }
  }
}

void testInvalidInputs() {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double infinity = std::numeric_limits<double>::infinity();
  rejects([] { WholeHistoryEstimator(0, 210.0); });
  for (const double invalid : {0.0, -1.0, nan, infinity}) {
    rejects([invalid] { WholeHistoryEstimator(2, invalid); });
  }
  for (const int invalid : {0, -1}) {
    rejects([invalid] { WholeHistoryEstimator(2, 210.0, invalid); });
  }
  // 不正な試合は拒否し、それまでの状態を変えない。
  WholeHistoryEstimator estimator(2, 210.0);
  estimator.addMatches({{0, 0, 0, 1, 1}});
  const auto before = estimator.refit();
  for (const Match& invalid : std::vector<Match>{
         {1, 0, -1, 1, 1}, {1, 0, 0, 2, 1}, {1, 0, 1, 1, 1}, {1, 0, 0, 1, 2}, {1, 0, 0, 1, -1}}) {
    rejects([&estimator, invalid] { estimator.addMatches({{1, 0, 1, 0, 1}, invalid}); });
  }
  // 再計算は前回の解から始まり、収束判定の幅（約1.7e-8）までは動く。拒否した組の1試合目
  // （BがAに勝つ）が追加されていれば両者のレートは等しくなり、差は100以上縮む。
  const auto after = estimator.refit();
  require(std::abs(after[0].rating - before[0].rating) < 1e-6 &&
          std::abs(after[1].rating - before[1].rating) < 1e-6,
          "Rejected matches must not be added");

  for (const int invalid : {0, -1}) {
    rejects([&estimator, invalid] { estimator.refitWithSweeps(invalid); });
  }

  const auto ignore = [](int, int, int, double) {};
  const auto abilities = generateLatentParameters(4, 0.0, 1.0, 61);
  const auto matches = generateMatches(abilities, 4, 4, 1.0, 62, 63);
  using project10::ratings::predictWholeHistoryAtCheckpoints;
  using project10::ratings::WholeHistoryCheckpointOptions;
  rejects([&matches, ignore] { predictWholeHistoryAtCheckpoints(4, 0, matches, 210.0, {}, ignore); });
  for (const int invalid : {0, -1}) {
    WholeHistoryCheckpointOptions badSweeps;
    badSweeps.sweepsPerCheckpoint = invalid;
    rejects([&matches, ignore, badSweeps] { predictWholeHistoryAtCheckpoints(4, 2, matches, 210.0, badSweeps, ignore); });
    WholeHistoryCheckpointOptions badWindow;
    badWindow.keptCheckpoints = invalid;
    rejects([&matches, ignore, badWindow] { predictWholeHistoryAtCheckpoints(4, 2, matches, 210.0, badWindow, ignore); });
  }
  auto uneven = matches;
  uneven.push_back({99, 0, 0, 1, 1});  // 最後に0と1だけが1試合多い
  rejects([&uneven, ignore] { predictWholeHistoryAtCheckpoints(4, 2, uneven, 210.0, {}, ignore); });
  auto selfMatch = matches;
  selfMatch.push_back({99, 0, 2, 2, 1});  // 最後の評価時点より後の自己対戦
  rejects([&selfMatch, ignore] { predictWholeHistoryAtCheckpoints(4, 4, selfMatch, 210.0, {}, ignore); });
}

}  // namespace

int main() {
  try {
    testNoGames();
    testTwoPlayers();
    testOptimality();
    testOrderAndDirection();
    testPriorAndExtremes();
    testCheckpoints();
    testOneSweepByHand();
    testSweepsContinueAndConverge();
    testCheckpointsWithOptions();
    testWindowBeforeAbsorption();
    testWindowAbsorptionByHand();
    testAggregationMatchesPerGame();
    testWindowAggregationMatchesPerGame();
    testInvalidInputs();
    std::cout << "Whole-history unit tests passed\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
