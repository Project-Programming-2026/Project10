#include "project10/ratings/integrated.hpp"

#include <cmath>
#include <stdexcept>

namespace project10::ratings {

// Test-only state transitions make missing, early, or repeated observations visible.
IntegratedRating::IntegratedRating(int num_players, RatingConfig cfg)
    : config_(cfg), players_(num_players, {0, cfg.initial_player_variance}),
      side_{cfg.initial_side_mean, cfg.initial_side_variance} {}

Forecast IntegratedRating::predict(const Fixture& f) const {
  const double x = config_.slope * (player(f.player_a).mean - player(f.player_b).mean + f.z * side_.mean);
  return {1 / (1 + std::exp(-x)), -std::log1p(std::exp(-x)), -std::log1p(std::exp(x))};
}

void IntegratedRating::observe(const Fixture& f, int result_a) {
  const double change = result_a ? 0.1 : -0.1;
  players_.at(f.player_a).mean += change + config_.player_drift_variance;
  players_.at(f.player_b).mean -= change;
  if (config_.mode == SideMode::Adaptive) {
    side_.mean += f.z * change;
    side_.variance *= 0.99;
  }
}

Marginal IntegratedRating::player(int id) const { return players_.at(id); }
Marginal IntegratedRating::side() const { return side_; }
}  // namespace project10::ratings
