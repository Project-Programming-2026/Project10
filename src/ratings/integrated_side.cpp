#include "project10/ratings/integrated_side.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace project10::ratings {
namespace {

// 標準正規分布の密度 phi(x) と累積分布 Phi(x)。
double normalPdf(double x) {
  const double twoPi = 2.0 * std::acos(-1.0);
  return std::exp(-0.5 * x * x) / std::sqrt(twoPi);
}

double normalCdf(double x) {
  return 0.5 * std::erfc(-x / std::sqrt(2.0));
}

// 大差の試合（y > 10）で Phi(-y) がほぼ 0 になるときの phi(-y) / Phi(-y) を求める。
// trueskill.cpp と同じ連分数展開を使い、0 / 0 や NaN を防ぐ。
double tailRatio(double y) {
  double fraction = 0.0;
  for (int k = 80; k >= 1; --k) {
    fraction = static_cast<double>(k) / (y + fraction);
  }
  return y + fraction;
}

void validateConfig(const FisherConfig& cfg) {
  if (!std::isfinite(cfg.rho) || cfg.rho <= 0.0 || cfg.rho > 1.0)
    throw std::invalid_argument("rho must be in (0, 1] and finite");
  if (!std::isfinite(cfg.ridge) || cfg.ridge <= 0.0)
    throw std::invalid_argument("ridge must be positive and finite");
  if (!std::isfinite(cfg.learning_rate) || cfg.learning_rate <= 0.0)
    throw std::invalid_argument("learning_rate must be positive and finite");
  if (!std::isfinite(cfg.max_step) || cfg.max_step <= 0.0)
    throw std::invalid_argument("max_step must be positive and finite");
  if (!std::isfinite(cfg.max_abs_side) || cfg.max_abs_side <= 0.0)
    throw std::invalid_argument("max_abs_side must be positive and finite");
}

void validateState(const FisherState& state) {
  if (!std::isfinite(state.mean))
    throw std::invalid_argument("state.mean must be finite");
  if (!std::isfinite(state.information) || state.information <= 0.0)
    throw std::invalid_argument("state.information must be positive and finite");
}

void validateMatchInput(double u, double c, int z, int result_a) {
  if (!std::isfinite(u))
    throw std::invalid_argument("u must be finite");
  if (!std::isfinite(c) || c <= 0.0)
    throw std::invalid_argument("c must be positive and finite");
  if (z != -1 && z != 0 && z != 1)
    throw std::invalid_argument("z must be -1, 0, or +1");
  if (result_a != 0 && result_a != 1)
    throw std::invalid_argument("result_a must be 0 or 1");
}

}  // namespace

FisherStep calculateSideFisherStep(double u, double c, int z, int result_a) {
  validateMatchInput(u, c, z, result_a);
  const double s = u / c;
  if (!std::isfinite(s)) throw std::overflow_error("u / c overflowed to a non-finite value");

  const double pA = normalCdf(s);
  if (z == 0) return FisherStep{pA, 0.0, 0.0};

  const double sign = (result_a == 1) ? 1.0 : -1.0;
  const double zVal = static_cast<double>(z);
  double gradient = 0.0;
  double information = 0.0;

  if (std::abs(s) <= 10.0) {
    // 通常域（|u / c| <= 10）: 仕様書 4.2 節の式をそのまま計算する。
    //   pA = Phi(s), pB = Phi(-s) (= 1 - pA), pdf = phi(s), J = z * pdf / c
    //   g = (y - pA) * J / (pA * pB),  I = J^2 / (pA * pB)
    const double pB = normalCdf(-s);
    const double pdf = normalPdf(s);
    const double ratio = (result_a == 1) ? (pdf / pA) : (pdf / pB);
    gradient = (sign * zVal * ratio) / c;
    const double j = pdf / c;
    information = (j * j) / (pA * pB);
  } else {
    // 大差の試合（|u / c| > 10）: pA や 1 - pA がほぼ 0 になり 0 / 0 が起きるため、
    // 連分数（tailRatio）と対数を使って安全に計算する。
    const double t = sign * s;
    const double ratio = (t < -10.0) ? tailRatio(-t) : normalPdf(t);
    gradient = (ratio == 0.0) ? 0.0 : (sign * zVal * ratio) / c;

    const double absS = std::abs(s);
    const double logSqrtTwoPi = 0.5 * std::log(2.0 * std::acos(-1.0));
    const double logInfo =
      -0.5 * absS * absS - logSqrtTwoPi + std::log(tailRatio(absS)) - 2.0 * std::log(c);
    information = std::exp(logInfo);
  }

  if (!std::isfinite(gradient) || !std::isfinite(information) || information < 0.0)
    throw std::runtime_error("Fisher step calculation resulted in an invalid value");
  return FisherStep{pA, gradient, information};
}

FisherState updateSideFisher(
  FisherState old, double u, double c, int z, int result_a, const FisherConfig& cfg
) {
  // 1. 設定・状態・試合入力を検証する
  validateConfig(cfg);
  validateState(old);
  validateMatchInput(u, c, z, result_a);

  // 2. 先後情報がない試合 (z = 0) では状態を変更しない
  if (z == 0) return old;

  // 3. 試合前の u, c から勾配 g_t と情報量 I_t を計算する
  const FisherStep step = calculateSideFisherStep(u, c, z, result_a);

  // 4. 累積情報量 H_t = rho * H_{t-1} + I_t を更新する
  const double nextInfo = cfg.rho * old.information + step.information;
  if (!std::isfinite(nextInfo) || nextInfo <= 0.0)
    throw std::runtime_error("Fisher information update resulted in an invalid value");

  // 5. 更新幅 eta * g_t / (H_t + lambda_0) を求め、上限と範囲に収める
  const double denom = nextInfo + cfg.ridge;
  if (!std::isfinite(denom) || denom <= 0.0)
    throw std::runtime_error("Fisher denominator resulted in an invalid value");
  const double rawStep = cfg.learning_rate * step.gradient / denom;
  if (!std::isfinite(rawStep))
    throw std::runtime_error("Fisher step update resulted in a non-finite value");

  const double clippedStep = std::clamp(rawStep, -cfg.max_step, cfg.max_step);
  const double nextMean = std::clamp(old.mean + clippedStep, -cfg.max_abs_side, cfg.max_abs_side);
  if (!std::isfinite(nextMean))
    throw std::runtime_error("Fisher side mean update resulted in a non-finite value");

  return FisherState{nextMean, nextInfo};
}

}  // namespace project10::ratings
