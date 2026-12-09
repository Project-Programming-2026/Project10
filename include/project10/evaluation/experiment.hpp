#pragma once

#include "project10/evaluation/mse.hpp"
#include "project10/evaluation/ranking.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace project10::evaluation {

class ExperimentEvaluator {
public:
  ExperimentEvaluator(const std::filesystem::path& run, int runID, int numPlayers,
                      int matchesPerPlayer, int interval);
  struct Result {
    std::vector<MseResult> conditionalMse, meanMse;
    std::vector<RankingResult> ranking;
  };
  Result score(const std::filesystem::path& predictions, bool conditional) const;
  double hiddenMseFloor() const { return hiddenMseFloor_; }

private:
  int runID_, rounds_, interval_;
  ProbabilityMatrix positive_, negative_, mean_;
  std::vector<double> latent_;
  double hiddenMseFloor_;
};

struct SeedMetric { std::uint64_t seed; double value; };
struct ConfidenceInterval { double lower, upper; };
struct PairedMetrics {
  std::vector<SeedMetric> differences;
  double mean;
  std::optional<double> sampleStddev;
  std::size_t improvements;
  std::optional<ConfidenceInterval> reference95;
};
PairedMetrics summarizePairedMetrics(const std::vector<SeedMetric>& candidate,
  const std::vector<SeedMetric>& baseline);

}  // namespace project10::evaluation
