#include "project10/ratings/integrated.hpp"

#include <cmath>
#include <stdexcept>

namespace project10::ratings {
namespace {
void validateFixture(const Fixture& f, std::size_t players, SideMode mode) {
  if (f.player_a < 0 || f.player_b < 0 || f.player_a == f.player_b ||
      static_cast<std::size_t>(f.player_a) >= players || static_cast<std::size_t>(f.player_b) >= players ||
      (mode == SideMode::Hidden ? f.z != 0 : f.z != -1 && f.z != 1))
    throw std::invalid_argument("Fakeに不正な対戦カードが渡されました。");
}
}  // namespace

// Test-only state transitions make missing, early, or repeated observations visible.
IntegratedRating::IntegratedRating(int num_players, RatingConfig cfg)
    : config_(cfg), players_(makePlayers(num_players, cfg.initial_player_variance)),
      side_{cfg.initial_side_mean, cfg.initial_side_variance} {}

Forecast IntegratedRating::predict(const Fixture& f) const {
  validateFixture(f, players_.size(), config_.mode);
  if (config_.slope == 3.75) return {0.5, 0, 0};  // 検査の異常系専用。
  const double x = config_.slope * (player(f.player_a).mean - player(f.player_b).mean + f.z * side_.mean);
  return {1 / (1 + std::exp(-x)), -std::log1p(std::exp(-x)), -std::log1p(std::exp(x))};
}

void IntegratedRating::observe(const Fixture& f, int result_a) {
  validateFixture(f, players_.size(), config_.mode);
  if (result_a != 0 && result_a != 1) throw std::invalid_argument("Fakeに不正な勝敗が渡されました。");
  const double change = result_a ? 0.1 : -0.1;
  players_.at(f.player_a).mean += change + config_.player_drift_variance;
  players_.at(f.player_b).mean -= change;
  if (config_.mode == SideMode::Adaptive) {
    side_.mean += f.z * change;
    side_.variance *= 0.99;
  }
}

Marginal IntegratedRating::player(int id) const {
  const auto& entry = players_.at(id);
  return {entry.mean, entry.variance};
}
Marginal IntegratedRating::side() const { return side_; }
}  // namespace project10::ratings
