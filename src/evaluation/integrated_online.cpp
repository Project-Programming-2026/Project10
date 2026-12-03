#include "project10/evaluation/integrated_online.hpp"
#include "project10/io/csv.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace project10::evaluation {

IntegratedOnlineMetrics evaluateIntegratedOnline(const std::string& path, int runID,
  std::vector<Match> matches, const std::optional<std::string>& conditions) {
  if (runID < 0 || matches.empty()) throw std::invalid_argument("試合前評価の入力が空か不正です。");
  const auto byID = [](const Match& a, const Match& b) { return a.matchID < b.matchID; };
  if (!std::is_sorted(matches.begin(), matches.end(), byID)) std::sort(matches.begin(), matches.end(), byID);
  for (std::size_t i = 0; i < matches.size(); ++i) {
    const auto& m = matches[i];
    if (m.matchID != i || m.playerA < 0 || m.playerB < 0 || m.playerA == m.playerB ||
        (m.resultA != 0 && m.resultA != 1))
      throw std::invalid_argument("履歴の試合ID・参加者または勝敗が不正です。");
  }
  if (conditions) io::readConditionsCsv(*conditions, matches);

  std::vector<std::optional<ratings::Forecast>> forecasts(matches.size());
  io::consumeIntegratedOnlineCsv(path, [&](const IntegratedOnlineRow& row) {
    if (row.runID != runID || row.matchID >= matches.size() || forecasts[row.matchID])
      throw std::invalid_argument("run IDが一致しないか、試合IDが未知または重複しています。");
    const auto& match = matches[row.matchID];
    if (row.fixture.player_a != match.playerA || row.fixture.player_b != match.playerB ||
        row.fixture.z != (conditions ? match.condition : 0))
      throw std::invalid_argument("予測ログの参加者または先後が履歴と一致しません。");
    forecasts[row.matchID] = row.forecast;
  });

  long double logLoss = 0, brier = 0;
  for (const auto& match : matches) {
    const auto& forecast = forecasts[match.matchID];
    if (!forecast) throw std::invalid_argument("試合前予測ログに欠落があります。");
    const double error = forecast->p_a - match.resultA;
    logLoss -= match.resultA ? forecast->log_p_a : forecast->log_p_b;
    brier += static_cast<long double>(error) * error;
  }
  const auto meanLogLoss = static_cast<double>(logLoss / matches.size());
  if (!std::isfinite(meanLogLoss)) throw std::overflow_error("Log Lossが数値範囲を超えました。");
  return {meanLogLoss, static_cast<double>(brier / matches.size())};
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
        mean[b][a] = 1.0 - mean[a][b];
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

namespace {

// 両側95%区間に用いるt分布の97.5%点を求める。
// 0〜tの密度を複合Simpson則で積分し、積分値0.475を二分探索する。
double studentCritical95(std::size_t degrees) {
  constexpr double pi = 3.14159265358979323846;
  if (degrees == 1) return std::tan(0.475 * pi);
  const double df = static_cast<double>(degrees);
  const double exponent = (df + 1.0) / 2.0;
  const double scale = std::exp(std::lgamma(exponent) - std::lgamma(df / 2.0)) / std::sqrt(df * pi);
  const auto density = [&](double x) { return scale * std::exp(-exponent * std::log1p(x * x / df)); };
  constexpr int intervals = 256;
  double lo = 0.0, hi = 5.0;
  for (int step = 0; step < 48; ++step) {
    const double mid = (lo + hi) / 2.0, width = mid / intervals;
    double sum = density(0.0) + density(mid);
    for (int i = 1; i < intervals; ++i) sum += (i % 2 == 0 ? 2.0 : 4.0) * density(i * width);
    if (sum * width / 3.0 < 0.475) lo = mid;
    else hi = mid;
  }
  return (lo + hi) / 2.0;
}
}  // namespace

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
  for (const auto& m : metrics.differences) mean += m.value;
  mean /= candidate.size();
  metrics.mean = static_cast<double>(mean);
  if (candidate.size() > 1) {
    for (const auto& m : metrics.differences) {
      const auto offset = m.value - mean;
      squares += offset * offset;
    }
    const auto sd = std::sqrt(squares / (candidate.size() - 1));
    metrics.sampleStddev = static_cast<double>(sd);
    const auto margin = studentCritical95(candidate.size() - 1) * sd /
      std::sqrt(static_cast<long double>(candidate.size()));
    const ConfidenceInterval interval{static_cast<double>(mean - margin), static_cast<double>(mean + margin)};
    if (!std::isfinite(interval.lower) || !std::isfinite(interval.upper))
      throw std::overflow_error("95% t区間が数値範囲を超えました。");
    metrics.reference95 = interval;
  }
  if (!std::isfinite(metrics.mean) || (metrics.sampleStddev && !std::isfinite(*metrics.sampleStddev)))
    throw std::overflow_error("対応差の集計が数値範囲を超えました。");
  return metrics;
}
}  // namespace project10::evaluation
