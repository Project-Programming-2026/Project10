#include "project10/evaluation/integrated_online.hpp"
#include "project10/io/csv.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace project10::evaluation {

IntegratedOnlineMetrics evaluateIntegratedOnline(const std::string& path, int runID,
  const std::vector<Match>& matches, bool hidden) {
  if (runID < 0 || matches.empty()) throw std::invalid_argument("試合前評価の入力が空か不正です。");
  std::unordered_map<std::uint64_t, const Match*> remaining;
  for (const auto& m : matches) {
    if (m.playerA < 0 || m.playerB < 0 || m.playerA == m.playerB ||
        (m.resultA != 0 && m.resultA != 1) || (!hidden && m.condition != -1 && m.condition != 1) ||
        !remaining.emplace(m.matchID, &m).second)
      throw std::invalid_argument("履歴のプレイヤーID・勝敗・先後または試合IDが不正です。");
  }

  long double logLoss = 0, brier = 0;
  io::consumeIntegratedOnlineCsv(path, [&](const IntegratedOnlineRow& row) {
    const auto found = remaining.find(row.matchID);
    if (row.runID != runID || found == remaining.end())
      throw std::invalid_argument("run IDが一致しないか、試合IDが未知または重複しています。");
    const auto& match = *found->second;
    if (row.fixture.player_a != match.playerA || row.fixture.player_b != match.playerB ||
        row.fixture.z != (hidden ? 0 : match.condition))
      throw std::invalid_argument("予測ログの参加者または先後が履歴と一致しません。");
    const auto p = row.forecast;
    const double error = p.p_a - match.resultA;
    logLoss -= static_cast<long double>(match.resultA ? p.log_p_a : p.log_p_b) / matches.size();
    brier += static_cast<long double>(error) * error / matches.size();
    remaining.erase(found);
  });
  if (!remaining.empty()) throw std::invalid_argument("試合前予測ログに欠落があります。");
  if (!std::isfinite(static_cast<double>(logLoss))) throw std::overflow_error("Log Lossが数値範囲を超えました。");
  return {static_cast<double>(logLoss), static_cast<double>(brier)};
}

IntegratedPairMetrics evaluateIntegratedPairs(const std::string& predictions,
  const std::string& positiveTruth, const std::string& negativeTruth,
  int runID, int numPlayers, int matchesPerPlayer, int interval) {
  auto mean = io::readGroundTruthCsv(positiveTruth, numPlayers);
  double floor = 0.0;
  {
    const auto negative = io::readGroundTruthCsv(negativeTruth, numPlayers);
    long double sum = 0.0;
    for (int a = 0; a < numPlayers; ++a) {
      for (int b = a + 1; b < numPlayers; ++b) {
        const double halfDifference = (mean[a][b] - negative[a][b]) / 2.0;
        sum += halfDifference * halfDifference;
        mean[a][b] = (mean[a][b] + negative[a][b]) / 2.0;
      }
    }
    floor = static_cast<double>(sum / (static_cast<long double>(numPlayers) * (numPlayers - 1) / 2.0));
  }
  MseEvaluator mse(runID, matchesPerPlayer, interval, std::move(mean));
  if (io::hasConditionalPredictions(predictions)) {
    std::map<std::tuple<int, int, int>, std::pair<int, double>> pending;
    io::consumeConditionalPredictionsCsv(predictions, [&](PredictionRow row, int z) {
      if (row.runID != runID) throw std::invalid_argument("予測のrun IDが一致しません。");
      const auto key = std::make_tuple(row.matchesPerPlayer, row.playerA, row.playerB);
      const auto [entry, inserted] = pending.try_emplace(key, z, row.probability);
      if (inserted) return;
      if (entry->second.first == z) throw std::invalid_argument("先後別の予測が重複しています。");
      row.probability = (row.probability + entry->second.second) / 2.0;
      mse.addPrediction(row);
      pending.erase(entry);
    });
    if (!pending.empty()) throw std::invalid_argument("先後の一方の予測が欠落しています。");
  } else {
    io::readPredictionsCsv(predictions, mse);
  }
  return {mse.finish(), floor};
}

PairedMetrics summarizePairedMetrics(const std::vector<SeedMetric>& candidate,
  const std::vector<SeedMetric>& baseline) {
  if (candidate.empty() || candidate.size() != baseline.size())
    throw std::invalid_argument("両手法のシード集合を揃えてください。");
  std::map<std::uint64_t, double> reference;
  for (const auto& m : baseline) {
    if (!std::isfinite(m.value) || !reference.emplace(m.seed, m.value).second)
      throw std::invalid_argument("基準の指標値またはシードが不正です。");
  }
  PairedMetrics metrics{};
  for (const auto& m : candidate) {
    const auto previous = reference.extract(m.seed);
    if (previous.empty() || !std::isfinite(m.value))
      throw std::invalid_argument("候補の指標値が不正か、シードが未知または重複しています。");
    const double difference = m.value - previous.mapped();
    if (!std::isfinite(difference)) throw std::overflow_error("指標の対応差が範囲外です。");
    metrics.differences.push_back({m.seed, difference});
    metrics.improvements += difference < 0.0;
  }
  std::sort(metrics.differences.begin(), metrics.differences.end(),
    [](const SeedMetric& a, const SeedMetric& b) { return a.seed < b.seed; });
  long double mean = 0.0, squares = 0.0;
  for (const auto& m : metrics.differences) mean += static_cast<long double>(m.value) / candidate.size();
  metrics.mean = static_cast<double>(mean);
  if (candidate.size() > 1) {
    for (const auto& m : metrics.differences) {
      const auto offset = m.value - mean;
      squares += offset * offset / (candidate.size() - 1);
    }
    metrics.sampleStddev = static_cast<double>(std::sqrt(squares));
  }
  if (!std::isfinite(metrics.mean) || (metrics.sampleStddev && !std::isfinite(*metrics.sampleStddev)))
    throw std::overflow_error("対応差の集計が数値範囲を超えました。");
  return metrics;
}
}  // namespace project10::evaluation
