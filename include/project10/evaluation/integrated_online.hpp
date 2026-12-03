#pragma once

#include "project10/evaluation/mse.hpp"
#include "project10/ratings/integrated.hpp"
#include "project10/simulation/matches.hpp"

#include <optional>
#include <string>

namespace project10::evaluation {

struct IntegratedOnlineRow {
  int runID;
  std::uint64_t matchID;
  ratings::Fixture fixture;
  ratings::Forecast forecast;
};

struct IntegratedOnlineMetrics { double logLoss, brier; };

// online.csvをIDで履歴に結合する。conditionsを省くのはHidden評価の場合だけ。
IntegratedOnlineMetrics evaluateIntegratedOnline(const std::string& path, int runID,
  std::vector<Match> matches, const std::optional<std::string>& conditions);

// 先後別の真値CSVと5列または6列の予測CSVを読む。6列は予測の先後も等重みで平均する。
struct IntegratedPairMetrics {
  std::vector<MseResult> marginalMse;
  double hiddenMseFloor;
};
IntegratedPairMetrics evaluateIntegratedPairs(const std::string& predictions,
  const std::string& positiveTruth, const std::string& negativeTruth,
  int runID, int numPlayers, int matchesPerPlayer, int interval);

struct SeedMetric { std::uint64_t seed; double value; };
struct ConfidenceInterval { double lower, upper; };
struct PairedMetrics {
  std::vector<SeedMetric> differences;
  double mean;
  std::optional<double> sampleStddev;  // 1組の場合は欠測。
  std::size_t improvements;
  std::optional<ConfidenceInterval> reference95;  // 2組以上で計算する。
};

// seedごとの候補値−基準値。負の差を改善と数える。欠落・重複・非有限値は例外。
PairedMetrics summarizePairedMetrics(const std::vector<SeedMetric>& candidate,
  const std::vector<SeedMetric>& baseline);
}  // namespace project10::evaluation
