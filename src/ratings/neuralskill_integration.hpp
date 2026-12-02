#pragma once

#include "project10/ratings/neuralskill.hpp"

#include <cfloat>
#include <cmath>

#if defined(__CUDACC__)
#define PROJECT10_NEURAL_HD __host__ __device__
#else
#define PROJECT10_NEURAL_HD
#endif

namespace project10::ratings::neural_detail {

constexpr double beta = 25.0 / 6.0;
constexpr double tau = 25.0 / 300.0;
constexpr double rootTwo = 1.4142135623730950488;
constexpr double matchNoise = rootTwo * beta;
constexpr double logSqrtTwoPi = 0.9189385332046727;  // 既存の 0.5 * log(2 * acos(-1)) の double 値。

struct Projection {
  double logMass;
  double mean;
  double variance;
};

enum class IntegralStatus { Success, RangeTooLarge, NoConvergence, InvalidMoments };

PROJECT10_NEURAL_HD inline bool finite(double value) {
  return value >= -DBL_MAX && value <= DBL_MAX;
}

PROJECT10_NEURAL_HD inline double score(double x, const NeuralSkillModel& model) {
  return model.slope * (model.bend == 0.0 ? x :
    (1.0 - model.bend) * x + model.bend * ::tanh(x));
}

PROJECT10_NEURAL_HD inline double cdf(double value, WinCurve curve) {
  if (curve == WinCurve::Logistic) {
    const double ratio = ::exp(-::fabs(value));
    return (value >= 0.0 ? 1.0 : ratio) / (1.0 + ratio);
  }
  return 0.5 * ::erfc(-value / rootTwo);
}

PROJECT10_NEURAL_HD inline double logCdf(double value, WinCurve curve) {
  if (curve == WinCurve::Logistic) return ::fmin(value, 0.0) - ::log1p(::exp(-::fabs(value)));
  if (value >= -10.0) return ::log(cdf(value, curve));
  const double tail = -value;
  double fraction = 0.0;
  for (int k = 80; k >= 1; --k) fraction = k / (tail + fraction);
  return -0.5 * value * value - logSqrtTwoPi - ::log(tail + fraction);
}

struct Moments {
  double values[3];
};

struct Density {
  const NeuralSkillModel& model;
  double center;
  double width;
  double importance;
  double origin = 0.0;
  double logScale = 0.0;

  PROJECT10_NEURAL_HD double logarithm(double z) const {
    return -0.5 * z * z + importance * logCdf(score(center + width * z, model), model.curve);
  }

  PROJECT10_NEURAL_HD Moments at(double z) const {
    const double value = ::exp(logarithm(z) - logScale);
    const double delta = z - origin;
    return {value, value * delta, value * delta * delta};
  }
};

struct QuadratureValues {
  Moments fine, coarse;
};

PROJECT10_NEURAL_HD inline QuadratureValues sampleNode(const Density& density, double middle,
                                                        double half, int i) {
  constexpr double nodes[]{0, .20778495500789847, .40584515137739717,
    .58608723546769113, .74153118559939444, .86486442335976907,
    .94910791234275852, .99145537112081264};
  constexpr double kronrod[]{.20948214108472783, .20443294007529889,
    .19035057806478541, .16900472663926790, .14065325971552592,
    .10479001032225018, .06309209262997855, .022935322010529225};
  constexpr double gauss[]{.41795918367346939, .38183005050511894,
    .27970539148927667, .12948496616886969};
  const auto left = density.at(middle - half * nodes[i]);
  const auto right = i == 0 ? Moments{} : density.at(middle + half * nodes[i]);
  QuadratureValues sample{};
  for (int j = 0; j < 3; ++j) {
    const double value = half * (left.values[j] + right.values[j]);
    sample.fine.values[j] = kronrod[i] * value;
    if (i % 2 == 0) sample.coarse.values[j] = gauss[i / 2] * value;
  }
  return sample;
}

struct SerialQuadrature {
  PROJECT10_NEURAL_HD QuadratureValues operator()(const Density& density, double middle, double half) const {
    QuadratureValues values{};
    for (int i = 0; i < 8; ++i) {
      const auto sample = sampleNode(density, middle, half, i);
      for (int j = 0; j < 3; ++j) {
        values.fine.values[j] += sample.fine.values[j];
        if (i % 2 == 0) values.coarse.values[j] += sample.coarse.values[j];
      }
    }
    return values;
  }

  PROJECT10_NEURAL_HD bool less(const Density& density, double first, double second) const {
    return density.logarithm(first) < density.logarithm(second);
  }
};

// Gauss 7点とKronrod 15点で、事後分布の3つのモーメントを照合する。
template <typename Quadrature>
PROJECT10_NEURAL_HD bool adaptiveIntegral(const Density& density, double low, double high,
                                            Moments& output, const Quadrature& quadrature, int depth = 24) {
  const double middle = low + (high - low) / 2, half = (high - low) / 2;
  const auto [fine, coarse] = quadrature(density, middle, half);
  bool converged = true;
  for (int j = 0; j < 3; ++j) {
    converged &= finite(fine.values[j]) &&
      ::fabs(fine.values[j] - coarse.values[j]) <= 1e-11 * (fine.values[0] + ::fabs(fine.values[j])) + 1e-300;
  }
  if (converged) {
    output = fine;
    return true;
  }
  if (depth == 0 || middle == low || middle == high) return false;
  Moments right{};
  if (!adaptiveIntegral(density, low, middle, output, quadrature, depth - 1) ||
      !adaptiveIntegral(density, middle, high, right, quadrature, depth - 1)) return false;
  for (int j = 0; j < 3; ++j) output.values[j] += right.values[j];
  return true;
}

template <typename Quadrature = SerialQuadrature>
PROJECT10_NEURAL_HD IntegralStatus integrateNumerically(double center, double width, int sign,
    const NeuralSkillModel& model, double importance, Projection& output, const Quadrature& quadrature = {}) {
  // 敗北を勝利へ反転し、尤度をzの単調増加関数に揃える。
  center *= sign;
  Density density{model, center, width, importance};
  double upper = 1.0;
  while (quadrature.less(density, upper / 2, upper)) {
    upper *= 2;
    if (upper > 65536) return IntegralStatus::RangeTooLarge;
  }
  double low = 0, high = upper;
  for (int i = 0; i < 80; ++i) {
    const double left = low + (high - low) / 3, right = high - (high - low) / 3;
    if (quadrature.less(density, left, right)) low = left;
    else high = right;
  }
  density.origin = (low + high) / 2;
  density.logScale = density.logarithm(density.origin);
  low = -12;
  high = ::fmax(12.0, upper + 12);
  if (high > 65536) return IntegralStatus::RangeTooLarge;
  const double transition = -center / width;
  for (int attempt = 0; attempt < 20; ++attempt) {
    // 1刻みの区切りに、曲線の中心と尺度を求めた位置を昇順に挿入する。
    Moments moments{};
    double regular = low + 1, originCut = density.origin;
    double transitionCut = transition > low && transition < high ? transition : high;
    for (double previous = low; previous < high;) {
      const double next = ::fmin(::fmin(regular, originCut), ::fmin(transitionCut, high));
      Moments part{};
      if (!adaptiveIntegral(density, previous, next, part, quadrature)) return IntegralStatus::NoConvergence;
      for (int j = 0; j < 3; ++j) moments.values[j] += part.values[j];
      if (regular == next) regular += 1;
      if (originCut == next) originCut = high;
      if (transitionCut == next) transitionCut = high;
      previous = next;
    }
    const double logMass = ::log(moments.values[0]) + density.logScale - logSqrtTwoPi;
    const double origin = density.origin;
    // 尤度の単調性と正規分布の裾から、除外した質量・モーメントの上界を求める。
    const double margin = ::log(4 * (1 + origin * origin + low * low + high * high));
    const double leftTail = logCdf(low, WinCurve::Probit) +
      importance * logCdf(score(center + width * low, model), model.curve);
    const double rightTail = logCdf(-high, WinCurve::Probit);
    if (finite(logMass) && ::fmax(leftTail, rightTail) + margin < logMass + ::log(5e-13)) {
      const double mean = moments.values[1] / moments.values[0];
      const double variance = moments.values[2] / moments.values[0] - mean * mean;
      if (!(variance > 0) || !finite(variance)) break;
      output = {logMass, sign * (origin + mean), variance};
      return IntegralStatus::Success;
    }
    low -= 4;
    high += ::fmax(4.0, high / 4);
    if (high > 65536) break;
  }
  return IntegralStatus::InvalidMoments;
}

PROJECT10_NEURAL_HD inline double location(double first, double second, int condition, double side) {
  return (first - second) / matchNoise + condition * side;
}

PROJECT10_NEURAL_HD inline void posterior(TrueSkillRating& a, TrueSkillRating& b, double qa, double qb,
                                          double total, const Projection& projection) {
  const TrueSkillRating nextA{a.mu + qa / total * projection.mean,
    ::sqrt(qa * (qb + qa * projection.variance) / (qa + qb))};
  const TrueSkillRating nextB{b.mu - qb / total * projection.mean,
    ::sqrt(qb * (qa + qb * projection.variance) / (qa + qb))};
  a = nextA;
  b = nextB;
}

}  // namespace project10::ratings::neural_detail

#undef PROJECT10_NEURAL_HD
