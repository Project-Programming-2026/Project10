#include "project10/evaluation/experiment.hpp"
#include "project10/io/csv.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <tuple>

namespace project10::evaluation {

ExperimentEvaluator::ExperimentEvaluator(const std::filesystem::path& run, int runID,
    int numPlayers, int matchesPerPlayer, int interval)
  : runID_(runID), rounds_(matchesPerPlayer), interval_(interval),
    positive_(io::readGroundTruthCsv((run / "ground_truth_positive.csv").string(), numPlayers)),
    negative_(io::readGroundTruthCsv((run / "ground_truth_negative.csv").string(), numPlayers)),
    mean_(positive_),
    latent_(io::readLatentParametersCsv((run / "latent_parameters.csv").string(), numPlayers)) {
  io::validatePlayersCsv((run / "players.csv").string(), numPlayers);
  long double sum = 0.0;
  for (int a = 0; a < numPlayers; ++a) {
    for (int b = a + 1; b < numPlayers; ++b) {
      const double halfDifference = (positive_[a][b] - negative_[a][b]) / 2.0;
      sum += halfDifference * halfDifference;
      mean_[a][b] = (positive_[a][b] + negative_[a][b]) / 2.0;
      mean_[b][a] = 1.0 - mean_[a][b];
    }
  }
  hiddenMseFloor_ = static_cast<double>(sum / (static_cast<long double>(numPlayers) * (numPlayers - 1) / 2.0));
}

ExperimentEvaluator::Result ExperimentEvaluator::score(const std::filesystem::path& predictions,
                                                       bool conditional) const {
  MseEvaluator positive(runID_, rounds_, interval_, positive_);
  MseEvaluator negative(runID_, rounds_, interval_, negative_);
  MseEvaluator mean(runID_, rounds_, interval_, mean_);
  RankingEvaluator ranking(runID_, rounds_, interval_, latent_, conditional);
  if (conditional) {
    // 行順に依存せず、同じ時点・ペアの先後を等重みで平均する。
    std::map<std::tuple<int, int, int>, double> pending;
    io::consumeConditionalPredictionsCsv(predictions.string(), [&](PredictionRow row, int z) {
      (z == 1 ? positive : negative).addPrediction(row);
      ranking.addConditionalPrediction(row, z);
      const auto key = std::make_tuple(row.matchesPerPlayer, row.playerA, row.playerB);
      const auto [entry, inserted] = pending.try_emplace(key, row.probability);
      if (inserted) return;
      row.probability = (row.probability + entry->second) / 2.0;
      mean.addPrediction(row);
      pending.erase(entry);
    });
  } else {
    io::consumePredictionsCsv(predictions.string(), [&](const PredictionRow& row) {
      positive.addPrediction(row);
      negative.addPrediction(row);
      mean.addPrediction(row);
      ranking.addPrediction(row);
    });
  }
  auto results = positive.finish();
  const auto other = negative.finish();
  for (std::size_t i = 0; i < results.size(); ++i) results[i].mse = (results[i].mse + other[i].mse) / 2.0;
  return {std::move(results), mean.finish(), ranking.finish()};
}

// 統合評価レビューの 52bcc97 / 864b115 から、集団単位の対応差と t 区間の計算を移植。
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
