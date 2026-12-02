#pragma once

#include "project10/ratings/neuralskillv2.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>

#if defined(__CUDACC__)
#define PROJECT10_HOST_DEVICE __host__ __device__
#else
#define PROJECT10_HOST_DEVICE
#endif

namespace project10::ratings::ranknet {

constexpr int sideIndex = RankNetModel::units * RankNetModel::stride;
constexpr int weightCount = sideIndex + 1;
constexpr int batchSize = 128;
constexpr int epochs = 30;
using Weights = decltype(RankNetModel{}.weights);

struct Features {
  double values[RankNetModel::inputs];
};

struct Example {
  Features first, second;
  int outcome;
  int condition;
};

struct OptimizerState {
  double weights[weightCount];
  double momentum[weightCount];
  double squared[weightCount];
  double firstDecay;
  double secondDecay;
};

inline OptimizerState startOptimizer(const Weights& initial) {
  OptimizerState state{};
  std::copy(initial.begin(), initial.end(), state.weights);
  state.firstDecay = state.secondDecay = 1.0;
  return state;
}

PROJECT10_HOST_DEVICE inline double score(const Features& features, const double* weights,
                                          double* derivatives = nullptr) {
  double result = 0.0;
  for (int unit = 0; unit < RankNetModel::units; ++unit) {
    const int offset = unit * RankNetModel::stride;
    const int bias = offset + RankNetModel::inputs;
    const int output = bias + 1;
    double value = weights[bias];
    for (int j = 0; j < RankNetModel::inputs; ++j) value += weights[offset + j] * features.values[j];
    const double activation = ::tanh(value);
    result += weights[output] * activation;
    if (derivatives) {
      const double factor = weights[output] * (1.0 - activation * activation);
      for (int j = 0; j < RankNetModel::inputs; ++j) derivatives[offset + j] = factor * features.values[j];
      derivatives[bias] = factor;
      derivatives[output] = activation;
    }
  }
  return result;
}

PROJECT10_HOST_DEVICE inline double prob(double logit) {
  const double ratio = ::exp(-::fabs(logit));
  return (logit >= 0.0 ? 1.0 : ratio) / (1.0 + ratio);
}

PROJECT10_HOST_DEVICE inline void exampleGradient(const Example& example, const double* weights,
                                                     double* gradient) {
  double first[sideIndex], second[sideIndex];
  const double a = score(example.first, weights, first);
  const double b = score(example.second, weights, second);
  const double error = prob(a - b + example.condition * weights[sideIndex]) - example.outcome;
  for (int j = 0; j < sideIndex; ++j) gradient[j] = error * (first[j] - second[j]);
  gradient[sideIndex] = error * example.condition;
}

PROJECT10_HOST_DEVICE inline void advanceBatch(OptimizerState& state) {
  state.firstDecay *= 0.9;
  state.secondDecay *= 0.999;
}

PROJECT10_HOST_DEVICE inline void updateWeight(OptimizerState& state, int index, double gradient,
                                               int batchCount, int epoch, double firstDecay, double secondDecay) {
  const double rate = epoch < 18 ? 0.008 : 0.004;
  const double value = gradient / batchCount + 1e-5 * state.weights[index];
  auto& momentum = state.momentum[index];
  auto& squared = state.squared[index];
  momentum = 0.9 * momentum + 0.1 * value;
  squared = 0.999 * squared + 0.001 * value * value;
  state.weights[index] -= rate * (momentum / (1.0 - firstDecay)) /
    (::sqrt(squared / (1.0 - secondDecay)) + 1e-8);
}

#ifdef PROJECT10_HAS_CUDA
std::optional<Weights> trainCuda(const std::vector<Example>& train, const Weights& initial,
                                 std::mt19937_64 rng);
#endif

}  // namespace project10::ratings::ranknet

#undef PROJECT10_HOST_DEVICE
