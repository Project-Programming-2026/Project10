#include "project10/ratings/integrated.hpp"

#include <algorithm>

namespace project10::ratings {
namespace {

RatingConfig validatedConfig(RatingConfig cfg) {
  if (!std::isfinite(cfg.slope) || cfg.slope <= 0.0 ||
      !std::isfinite(cfg.initial_player_variance) || cfg.initial_player_variance <= 0.0 ||
      !std::isfinite(cfg.player_drift_variance) || cfg.player_drift_variance < 0.0 ||
      !std::isfinite(cfg.initial_side_mean) || !std::isfinite(cfg.initial_side_variance)) {
    throw std::invalid_argument("統合レーティングの設定値が不正です。");
  }

  const bool validSide =
    (cfg.mode == SideMode::Hidden && cfg.initial_side_mean == 0.0 && cfg.initial_side_variance == 0.0) ||
    (cfg.mode == SideMode::Fixed && cfg.initial_side_variance == 0.0) ||
    (cfg.mode == SideMode::Adaptive && cfg.initial_side_variance > 0.0);
  if (!validSide) {
    throw std::invalid_argument("先手効果のモードまたは初期値が不正です。");
  }
  return cfg;
}

void validateFixture(const Fixture& fixture, SideMode mode) {
  if (fixture.player_a == fixture.player_b ||
      (mode == SideMode::Hidden ? fixture.z != 0 : fixture.z != 1 && fixture.z != -1)) {
    throw std::invalid_argument("対戦カードの選手または先後の指定が不正です。");
  }
}

struct MatchDistribution {
  double standardizedMean;
  double aWeight;
  double bWeight;
  double sideWeight;
  double noiseWeight;
};

MatchDistribution matchDistribution(Marginal a, Marginal b, Marginal side, int z, double slope) {
  const double scale = std::min(slope, 1.0);
  const double aDeviation = scale * std::sqrt(a.variance);
  const double bDeviation = scale * std::sqrt(b.variance);
  const double sideDeviation = std::abs(z) * scale * std::sqrt(side.variance);
  const double noiseDeviation = scale / slope;
  const double deviation = std::hypot(std::hypot(aDeviation, bDeviation),
                                      std::hypot(sideDeviation, noiseDeviation));
  const double difference = a.mean - b.mean + z * side.mean;
  const double standardizedMean = (difference * scale) / deviation;
  if (!std::isfinite(standardizedMean) || !std::isfinite(deviation) || deviation <= 0.0) {
    throw std::overflow_error("対戦のプロビット計算が数値範囲を超えました。");
  }
  return {standardizedMean, aDeviation / deviation, bDeviation / deviation,
          sideDeviation / deviation, noiseDeviation / deviation};
}

constexpr double sqrtTwo = 1.4142135623730950488;
constexpr double halfLogTwoPi = 0.91893853320467274178;

double logNormalDensity(double x) {
  return (-0.5 * x) * x - halfLogTwoPi;
}

struct TruncatedNormal {
  double inverseMillsRatio;
  double variance;
};

TruncatedNormal negativeTail(double x) {
  double fraction = 0.0;
  double negativeDerivative = 0.0;
  for (int k = 80; k >= 1; --k) {
    const double denominator = x + fraction;
    fraction = k / denominator;
    negativeDerivative = (fraction / denominator) * (1.0 - negativeDerivative);
  }
  return {x + fraction, negativeDerivative};
}

double logLowerTail(double x) {
  if (x < -10.0) {
    return logNormalDensity(x) - std::log(negativeTail(-x).inverseMillsRatio);
  }
  return std::log(0.5 * std::erfc(-x / sqrtTwo));
}

TruncatedNormal winnerMoments(double x) {
  if (x < -10.0) {
    return negativeTail(-x);
  }
  const double ratio = std::exp(logNormalDensity(x)) / (0.5 * std::erfc(-x / sqrtTwo));
  return {ratio, std::fma(-ratio, ratio + x, 1.0)};
}

Marginal updatedMarginal(Marginal prior, double signedWeight, double otherWeight,
                         const TruncatedNormal& moments) {
  const double deviation = std::sqrt(prior.variance);
  const double mean = std::fma(deviation * signedWeight, moments.inverseMillsRatio, prior.mean);
  const double posteriorDeviation =
    deviation * std::hypot(otherWeight, signedWeight * std::sqrt(moments.variance));
  const double variance = posteriorDeviation * posteriorDeviation;
  if (!std::isfinite(mean) || !std::isfinite(variance) || variance <= 0.0) {
    throw std::overflow_error("更新後の平均または分散が数値範囲を超えました。");
  }
  return {mean, variance};
}

}

IntegratedRating::IntegratedRating(int num_players, RatingConfig cfg)
  : config_(validatedConfig(cfg)),
    players_(makePlayers(num_players, cfg.initial_player_variance)),
    side_{cfg.initial_side_mean, cfg.initial_side_variance} {}

Forecast IntegratedRating::predict(const Fixture& fixture) const {
  validateFixture(fixture, config_.mode);
  const auto match = matchDistribution(player(fixture.player_a), player(fixture.player_b),
                                       side_, fixture.z, config_.slope);
  const double lowerLog = logLowerTail(-std::abs(match.standardizedMean));
  const double upperLog = std::log1p(-std::exp(lowerLog));
  const Forecast forecast = match.standardizedMean < 0.0
    ? Forecast{std::exp(lowerLog), lowerLog, upperLog}
    : Forecast{-std::expm1(lowerLog), upperLog, lowerLog};
  validateForecast(forecast);
  return forecast;
}

void IntegratedRating::observe(const Fixture& fixture, int result_a) {
  validateFixture(fixture, config_.mode);
  if (result_a != 0 && result_a != 1) {
    throw std::invalid_argument("勝敗は0または1で指定してください。");
  }
  auto& a = players_.at(fixture.player_a);
  auto& b = players_.at(fixture.player_b);
  const Marginal priorA{a.mean, a.variance + config_.player_drift_variance};
  const Marginal priorB{b.mean, b.variance + config_.player_drift_variance};
  const auto match = matchDistribution(priorA, priorB, side_, fixture.z, config_.slope);
  const double sign = 2 * result_a - 1;
  const auto moments = winnerMoments(sign * match.standardizedMean);
  const double sharedWeight = std::hypot(match.sideWeight, match.noiseWeight);
  const auto nextA = updatedMarginal(priorA, sign * match.aWeight,
                                     std::hypot(match.bWeight, sharedWeight), moments);
  const auto nextB = updatedMarginal(priorB, -sign * match.bWeight,
                                     std::hypot(match.aWeight, sharedWeight), moments);
  const auto nextSide = config_.mode == SideMode::Adaptive
    ? updatedMarginal(side_, sign * fixture.z * match.sideWeight,
                      std::hypot(match.aWeight, match.bWeight, match.noiseWeight), moments)
    : side_;

  a = {a.id, nextA.mean, nextA.variance};
  b = {b.id, nextB.mean, nextB.variance};
  side_ = nextSide;
}

Marginal IntegratedRating::player(int id) const {
  const auto& playerState = players_.at(id);
  return {playerState.mean, playerState.variance};
}

Marginal IntegratedRating::side() const {
  return side_;
}

}
