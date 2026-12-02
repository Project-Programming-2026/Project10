#pragma once

#include "project10/ratings/trueskill.hpp"

#include <array>

namespace project10::ratings {

enum class WinCurve { Probit, Logistic, Neural };
enum class UpdateScope { Pair, Linked };

struct NeuralSkillModel {
  WinCurve curve = WinCurve::Neural;
  bool usesSide = false;
  double slope = 1.0;
  double bend = 0.0;
  double side = 0.0;
};

struct NeuralSkillFit {
  NeuralSkillModel model;
  double logLoss;
};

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

double neuralSkillLink(double skillDifference, int condition, const NeuralSkillModel& model);
double predictNeuralSkill(const TrueSkillRating& a, const TrueSkillRating& b,
                         int condition, const NeuralSkillModel& model);
void updateNeuralSkill(TrueSkillRating& a, TrueSkillRating& b, int resultA,
                       int condition, const NeuralSkillModel& model);
NeuralSkillFit fitNeuralSkill(int numPlayers, const std::vector<Match>& matches,
                            WinCurve curve, bool usesSide);
double writeNeuralSkillPredictions(std::ostream& output, int runID, int numPlayers, int interval,
                                   const std::vector<Match>& matches, const NeuralSkillModel& model,
                                   UpdateScope scope = UpdateScope::Pair,
                                   const std::vector<double>& weights = {});

RankNetFit fitRankNet(int numPlayers, const std::vector<Match>& matches,
                     bool usesSide);
double writeRankNetPredictions(std::ostream& output, int runID, int numPlayers, int interval,
                              const std::vector<Match>& matches, const RankNetModel& model);

}
