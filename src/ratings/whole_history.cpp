// 全履歴推定の事後最頻値・RD・予測。目的と出典はwhole_history.hppを参照。

#include "project10/ratings/whole_history.hpp"

#include "project10/ratings/glicko.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace project10::ratings {
namespace {

constexpr double unratedRating = 1500.0;  // レート尺度の中心
constexpr double scaleFactor = 173.7178;  // レート尺度とGlicko-2尺度の比（Glicko-2の原典の値）
// 1人ずつのニュートン更新の幅（Glicko-2尺度）がすべてこの値以下になったら収束とする。
// レート尺度では約1.7e-8で、予測勝率への影響は無視できる。
constexpr double tolerance = 1e-10;
// 1,000人・各200試合・事前分布のRD 350でも収束まで900回未満だった。大きく超えたら収束失敗とする。
constexpr int maxSweeps = 100000;

bool isPositiveFinite(double value) {
  return std::isfinite(value) && value > 0.0;
}

// Bradley–Terryモデルの期待スコア。引数はGlicko-2尺度のレート差（自分 − 相手）。
double expectedScore(double scaledDifference) {
  return 1.0 / (1.0 + std::exp(-scaledDifference));
}

// 既知のID・自己対戦でない・勝敗が0か1のすべてを満たすか。
void requireValidMatches(const std::vector<Match>& matches, std::size_t numPlayers) {
  const auto isKnown = [numPlayers](int id) {
    return id >= 0 && static_cast<std::size_t>(id) < numPlayers;
  };
  for (const Match& match : matches) {
    if (!isKnown(match.playerA) || !isKnown(match.playerB) || match.playerA == match.playerB ||
        (match.resultA != 0 && match.resultA != 1)) {
      throw std::invalid_argument("Invalid match for whole-history estimation");
    }
  }
}

}  // namespace

WholeHistoryEstimator::WholeHistoryEstimator(int numPlayers, double priorRatingDeviation,
                                             std::optional<int> keptBatches)
  : keptBatches_(keptBatches) {
  if (numPlayers <= 0 || !isPositiveFinite(priorRatingDeviation) || (keptBatches && *keptBatches < 1)) {
    throw std::invalid_argument("Invalid whole-history parameters");
  }
  const double priorScaledDeviation = priorRatingDeviation / scaleFactor;
  const double priorPrecision = 1.0 / (priorScaledDeviation * priorScaledDeviation);
  if (!isPositiveFinite(priorPrecision)) {
    throw std::invalid_argument("Invalid whole-history prior");
  }
  const auto size = static_cast<std::size_t>(numPlayers);
  anchorMeans_.assign(size, 0.0);  // 事前分布の中心は0（レート1500）
  anchorPrecisions_.assign(size, priorPrecision);
  records_.resize(size);
  recordIndex_.resize(size);
  games_.resize(size);
  scaledRatings_.assign(size, 0.0);
  estimates_.assign(size, {unratedRating, priorRatingDeviation});
}

void WholeHistoryEstimator::addMatches(const std::vector<Match>& matches) {
  requireValidMatches(matches, records_.size());  // 途中まで追加した状態を残さないよう、先に検証する。
  for (const Match& match : matches) {
    addResult(match.playerA, match.playerB, match.resultA);
    addResult(match.playerB, match.playerA, 1 - match.resultA);
  }
  addedBatches_++;
}

void WholeHistoryEstimator::addResult(int player, int opponent, int score) {
  auto& records = records_[player];
  const auto [position, inserted] = recordIndex_[player].try_emplace(opponent, records.size());
  if (inserted) records.push_back({opponent, 0, 0});
  Record& record = records[position->second];
  record.games++;
  record.wins += score;
  if (keptBatches_) games_[player].push_back({opponent, score, addedBatches_});
}

double WholeHistoryEstimator::sweep() {
  // 1人ずつ、他の人の推定値を固定したニュートン更新を行う（Gauss–Seidel法の1回分）。
  // 対数事後確率は厳密に凹なので、各人の更新は事後最頻値へ向かう。
  double largestStep = 0.0;
  for (std::size_t player = 0; player < records_.size(); player++) {
    const double rating = scaledRatings_[player];
    // 各人の正規分布（全試合を保持するなら事前分布）の項。
    double gradient = -(rating - anchorMeans_[player]) * anchorPrecisions_[player];
    double information = anchorPrecisions_[player];  // 負のヘッセ行列の対角成分
    for (const Record& record : records_[player]) {
      const double expected = expectedScore(rating - scaledRatings_[record.opponent]);
      gradient += record.wins - record.games * expected;
      information += record.games * expected * (1.0 - expected);
    }
    const double step = gradient / information;
    scaledRatings_[player] = rating + step;
    largestStep = std::max(largestStep, std::abs(step));
  }
  if (!std::isfinite(largestStep)) {
    throw std::runtime_error("Whole-history estimation produced a non-finite value");
  }
  return largestStep;
}

const std::vector<WholeHistoryEstimate>& WholeHistoryEstimator::refit() {
  for (int count = 0;; count++) {
    if (count == maxSweeps) {
      throw std::runtime_error("Whole-history estimation did not converge");
    }
    if (sweep() <= tolerance) break;
  }
  updateEstimates();
  absorbOldBatches();
  return estimates_;
}

const std::vector<WholeHistoryEstimate>& WholeHistoryEstimator::refitWithSweeps(int sweeps) {
  if (sweeps < 1) {
    throw std::invalid_argument("The number of whole-history sweeps must be positive");
  }
  for (int count = 0; count < sweeps; count++) sweep();
  updateEstimates();
  absorbOldBatches();
  return estimates_;
}

void WholeHistoryEstimator::absorbOldBatches() {
  if (!keptBatches_) return;
  const auto kept = static_cast<std::size_t>(*keptBatches_);
  while (addedBatches_ - absorbedBatches_ > kept) {
    // 最も古いまとまりの対数尤度を、今の推定値（相手も今の値に固定）の周りで2次近似する：
    // ℓ(x) ≈ ℓ(x̂) + g (x − x̂) − h (x − x̂)² / 2。正規分布 N(m, 1/a) との積は
    // 精度 a + h、平均 (a m + h x̂ + g) / (a + h) の正規分布になる。今の推定値とRDは変わらない。
    // 取り込んだ試合は相手ごとの記録から引き、対戦数が0になった記録は消す。
    for (std::size_t player = 0; player < games_.size(); player++) {
      auto& games = games_[player];
      const double rating = scaledRatings_[player];
      double gradient = 0.0;
      double information = 0.0;
      std::size_t count = 0;
      for (; count < games.size() && games[count].batch == absorbedBatches_; count++) {
        const Game& game = games[count];
        const double expected = expectedScore(rating - scaledRatings_[game.opponent]);
        gradient += game.score - expected;
        information += expected * (1.0 - expected);
        auto& records = records_[player];
        auto& index = recordIndex_[player];
        const std::size_t position = index.at(game.opponent);
        records[position].games--;
        records[position].wins -= game.score;
        if (records[position].games == 0) {  // 末尾の記録を空いた位置へ移して消す
          records[position] = records.back();
          index[records[position].opponent] = position;
          records.pop_back();
          index.erase(game.opponent);
        }
      }
      if (count == 0) continue;
      const double precision = anchorPrecisions_[player] + information;
      anchorMeans_[player] =
        (anchorPrecisions_[player] * anchorMeans_[player] + information * rating + gradient) / precision;
      anchorPrecisions_[player] = precision;
      games.erase(games.begin(), games.begin() + static_cast<std::ptrdiff_t>(count));
      if (!std::isfinite(anchorMeans_[player]) || !isPositiveFinite(anchorPrecisions_[player])) {
        throw std::runtime_error("Whole-history estimation produced a non-finite value");
      }
    }
    absorbedBatches_++;
  }
}

const std::vector<WholeHistoryEstimate>& WholeHistoryEstimator::updateEstimates() {
  // RD：相手を現在の推定値に固定した1人分のヘッセ行列から、事後分布の標準偏差を近似する。
  // refit()では事後最頻値、refitWithSweeps()では指定回数だけ更新した点で計算する。
  const auto numPlayers = records_.size();
  for (std::size_t player = 0; player < numPlayers; player++) {
    double information = anchorPrecisions_[player];
    for (const Record& record : records_[player]) {
      const double expected = expectedScore(scaledRatings_[player] - scaledRatings_[record.opponent]);
      information += record.games * expected * (1.0 - expected);
    }
    estimates_[player] = {unratedRating + scaleFactor * scaledRatings_[player],
                          scaleFactor / std::sqrt(information)};
    if (!std::isfinite(estimates_[player].rating) ||
        !isPositiveFinite(estimates_[player].ratingDeviation)) {
      throw std::runtime_error("Whole-history estimation produced a non-finite value");
    }
  }
  return estimates_;
}

double calculateWholeHistoryWinProbability(
  const WholeHistoryEstimate& playerA,
  const WholeHistoryEstimate& playerB
) {
  return calculateGlickoWinProbability({playerA.rating, playerA.ratingDeviation},
                                       {playerB.rating, playerB.ratingDeviation});
}

void predictWholeHistoryAtCheckpoints(
  int numPlayers,
  int interval,
  const std::vector<Match>& matches,
  double priorRatingDeviation,
  const WholeHistoryCheckpointOptions& options,
  const WholeHistoryPredictionConsumer& consume
) {
  if (interval <= 0) {
    throw std::invalid_argument("Invalid whole-history evaluation interval");
  }
  const auto& sweepsPerCheckpoint = options.sweepsPerCheckpoint;
  if (sweepsPerCheckpoint && *sweepsPerCheckpoint < 1) {
    throw std::invalid_argument("The number of whole-history sweeps must be positive");
  }
  // keptCheckpointsの検証はWholeHistoryEstimatorが行う（1以上）。
  WholeHistoryEstimator estimator(numPlayers, priorRatingDeviation, options.keptCheckpoints);
  // 最後の評価時点より後の試合も含めて、添字に使う前に検証する。
  requireValidMatches(matches, static_cast<std::size_t>(numPlayers));
  std::vector<int> counts(static_cast<std::size_t>(numPlayers), 0);  // 各人の累積対戦数
  int checkpoint = interval;  // 次の評価時点（各人の累積対戦数）
  int reached = 0;            // 次の評価時点に達した人数
  std::size_t added = 0;      // estimatorへ追加済みの試合数
  for (std::size_t index = 0; index < matches.size(); index++) {
    for (const int player : {matches[index].playerA, matches[index].playerB}) {
      if (++counts[player] == checkpoint) reached++;
    }
    if (reached < numPlayers) continue;
    if (!std::all_of(counts.begin(), counts.end(), [checkpoint](int count) { return count == checkpoint; })) {
      throw std::invalid_argument("Match counts differ at a whole-history evaluation point");
    }
    estimator.addMatches({matches.begin() + added, matches.begin() + index + 1});
    added = index + 1;
    const auto& estimates =
      sweepsPerCheckpoint ? estimator.refitWithSweeps(*sweepsPerCheckpoint) : estimator.refit();
    for (int a = 0; a < numPlayers; a++) {
      for (int b = a + 1; b < numPlayers; b++) {
        consume(checkpoint, a, b, calculateWholeHistoryWinProbability(estimates[a], estimates[b]));
      }
    }
    checkpoint += interval;
    reached = 0;
  }
  if (!std::all_of(counts.begin(), counts.end(), [&counts](int count) { return count == counts.front(); })) {
    throw std::invalid_argument("Match counts differ at the end of the whole-history input");
  }
}

}  // namespace project10::ratings
