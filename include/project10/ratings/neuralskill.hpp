#pragma once

#include "project10/ratings/trueskill.hpp"

namespace project10::ratings {

enum class WinCurve { Probit, Logistic, Neural };
enum class UpdateScope { Pair, Linked };
enum class TrainingDevice { Auto, Cpu, Cuda };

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
  bool usedCuda = false;
};

double neuralSkillLink(double skillDifference, int condition, const NeuralSkillModel& model);
double predictNeuralSkill(const TrueSkillRating& a, const TrueSkillRating& b,
                         int condition, const NeuralSkillModel& model);
void updateNeuralSkill(TrueSkillRating& a, TrueSkillRating& b, int resultA,
                       int condition, const NeuralSkillModel& model);
NeuralSkillFit fitNeuralSkill(int numPlayers, const std::vector<Match>& matches,
                            WinCurve curve, bool usesSide, TrainingDevice device = TrainingDevice::Auto);
double writeNeuralSkillPredictions(std::ostream& output, int runID, int numPlayers, int interval,
                                   const std::vector<Match>& matches, const NeuralSkillModel& model,
                                   UpdateScope scope = UpdateScope::Pair,
                                   const std::vector<double>& weights = {}, std::ostream* online = nullptr);

}
