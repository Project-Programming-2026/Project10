#pragma once

#include "project10/ratings/neuralskill.hpp"

#include <memory>

namespace project10::ratings::neural_detail {

class CudaLogisticLoss {
 public:
  CudaLogisticLoss(int numPlayers, const std::vector<Match>& matches, bool requireWideWaves);
  ~CudaLogisticLoss();
  explicit operator bool() const;
  double evaluate(const NeuralSkillModel& model);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace project10::ratings::neural_detail
