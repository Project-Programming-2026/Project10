#pragma once

#include "project10/ratings/neuralskill.hpp"

#include <array>

namespace project10::ratings {

struct RankNetModel {
  static constexpr int inputs = 4;
  static constexpr int units = 6;
  static constexpr int stride = inputs + 2;
  std::array<double, units * stride + 1> weights{};
  bool usesSide = false;
};

struct RankNetFit {
  RankNetModel model;
  double logLoss;
};

RankNetFit fitRankNet(int numPlayers, const std::vector<Match>& matches,
                     bool usesSide);
double writeRankNetPredictions(std::ostream& output, int runID, int numPlayers, int interval,
                              const std::vector<Match>& matches, const RankNetModel& model);

}
