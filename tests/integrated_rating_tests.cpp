#include "project10/ratings/integrated.hpp"
#include "project10/ratings/neuralskill.hpp"
#include "project10/ratings/trueskill.hpp"

#include <array>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>

using namespace project10::ratings;

namespace {

void require(bool condition, const char* label) {
  if (!condition) throw std::runtime_error(label);
}

void near(double actual, double expected, double tolerance, const char* label) {
  if (std::isfinite(actual) && std::abs(actual - expected) <= tolerance) return;
  std::ostringstream message;
  message << std::setprecision(17) << label << " actual=" << actual << " expected=" << expected
          << " tolerance=" << tolerance;
  throw std::runtime_error(message.str());
}

void checkMarginal(Marginal actual, Marginal expected, double tolerance, const char* label) {
  near(actual.mean, expected.mean, tolerance, label);
  near(actual.variance, expected.variance, tolerance, label);
}

template <typename Exception, typename Action>
void rejects(Action action, const char* label) {
  try {
    action();
  } catch (const Exception&) {
    return;
  }
  throw std::runtime_error(label);
}

void checkSameState(const IntegratedRating& actual, const IntegratedRating& expected) {
  require(actual.players().size() == expected.players().size(), "player count changed");
  for (const auto& state : expected.players()) {
    require(actual.players().at(state.id).id == state.id, "player ID changed");
    checkMarginal(actual.player(state.id), {state.mean, state.variance}, 0.0, "player changed");
  }
  checkMarginal(actual.side(), expected.side(), 0.0, "side changed");
}

void testFirstMatch() {
  IntegratedRating rating(3, {});
  const auto& players = rating.players();
  const auto* storage = players.data();
  for (int id = 0; id < 3; ++id) {
    require(players.at(id).id == id, "initial player ID");
    checkMarginal(rating.player(id), {0, 2}, 0.0, "initial player");
  }
  checkMarginal(rating.side(), {0, 0.5}, 0.0, "initial side");
  const auto initial = rating;
  const auto forecast = rating.predict({0, 1, 1});
  near(forecast.p_a, 0.5, 1e-15, "T1 initial win probability");
  near(forecast.log_p_a, std::log(0.5), 1e-15, "T1 initial A log probability");
  near(forecast.log_p_b, std::log(0.5), 1e-15, "T1 initial B log probability");
  checkSameState(rating, initial);

  rating.observe({0, 1, 1}, 1);
  checkMarginal(rating.player(0), {0.680438239729, 1.537003801914}, 1e-12, "T1 player A");
  checkMarginal(rating.player(1), {-0.680438239729, 1.537003801914}, 1e-12, "T1 player B");
  checkMarginal(rating.side(), {0.170109559932, 0.471062737620}, 1e-12, "T1 side");
  checkMarginal(rating.player(2), {0, 2}, 0.0, "unplayed player");
  require(players.data() == storage && players.size() == 3, "shared Player storage changed");
  require(players.at(0).id == 0 && players.at(1).id == 1 && players.at(2).id == 2, "updated player ID");
  checkMarginal({players.at(0).mean, players.at(0).variance}, rating.player(0), 0.0, "Player view");

  auto later = initial;
  later.observe({0, 1, -1}, 1);
  checkMarginal(later.side(), {-rating.side().mean, rating.side().variance}, 1e-14, "side reversal");
}

struct QuadratureResult {
  double outcomeProbability;
  Marginal marginal;
};

QuadratureResult integrateMarginal(Marginal prior, double weight, double restMean, double restVariance,
                                  double slope, int result) {
  constexpr int steps = 4000;
  constexpr double step = 20.0 / steps;
  const double deviation = std::sqrt(prior.variance);
  const double scale = std::sqrt(restVariance + 1.0 / (slope * slope));
  const double densityScale = 1.0 / std::sqrt(2.0 * std::acos(-1.0));
  std::array<double, 3> integrals{};
  for (int n = 0; n <= steps; ++n) {
    const double x = -10.0 + n * step;
    const double value = prior.mean + deviation * x;
    const double difference = weight * value + restMean;
    const double likelihood = 0.5 * std::erfc((1 - 2 * result) * difference / (std::sqrt(2.0) * scale));
    const int simpsonWeight = (n == 0 || n == steps) ? 1 : (n % 2 == 0 ? 2 : 4);
    const double mass = simpsonWeight * step / 3.0 * densityScale * std::exp(-x * x / 2.0) * likelihood;
    integrals[0] += mass;
    integrals[1] += mass * value;
    integrals[2] += mass * value * value;
  }
  const double mean = integrals[1] / integrals[0];
  return {integrals[0], {mean, integrals[2] / integrals[0] - mean * mean}};
}

void testSymmetryAndQuadrature() {
  RatingConfig cfg;
  cfg.slope = 1.7;
  cfg.initial_side_mean = 0.36;
  cfg.initial_side_variance = 0.8;
  IntegratedRating prior(3, cfg);
  for (int y : {1, 0, 1}) prior.observe({0, 2, 1}, y);
  const auto a = prior.player(0);
  const auto b = prior.player(1);
  const auto h = prior.side();
  for (int z : {-1, 1}) {
    const auto p = prior.predict({0, 1, z});
    const auto reverse = prior.predict({1, 0, -z});
    near(p.p_a + reverse.p_a, 1.0, 1e-14, "T2 complementary forecasts");
    near(p.log_p_a, reverse.log_p_b, 1e-14, "T2 A log symmetry");
    near(p.log_p_b, reverse.log_p_a, 1e-14, "T2 B log symmetry");
    for (int y : {0, 1}) {
      const auto expectedA = integrateMarginal(a, 1, -b.mean + z * h.mean, b.variance + h.variance, cfg.slope, y);
      const auto expectedB = integrateMarginal(b, -1, a.mean + z * h.mean, a.variance + h.variance, cfg.slope, y);
      const auto expectedH = integrateMarginal(h, z, a.mean - b.mean, a.variance + b.variance, cfg.slope, y);
      const double logProbability = y == 1 ? p.log_p_a : p.log_p_b;
      near(std::exp(logProbability), expectedA.outcomeProbability, 1e-8, "T2 forecast quadrature");
      auto next = prior;
      auto swapped = prior;
      next.observe({0, 1, z}, y);
      swapped.observe({1, 0, -z}, 1 - y);
      checkMarginal(next.player(0), swapped.player(0), 1e-14, "T2 swapped A");
      checkMarginal(next.player(1), swapped.player(1), 1e-14, "T2 swapped B");
      checkMarginal(next.side(), swapped.side(), 1e-14, "T2 swapped side");
      checkMarginal(next.player(0), expectedA.marginal, 1e-8, "T2 A posterior quadrature");
      checkMarginal(next.player(1), expectedB.marginal, 1e-8, "T2 B posterior quadrature");
      checkMarginal(next.side(), expectedH.marginal, 1e-8, "T2 side posterior quadrature");
    }
  }
}

void requireActive(Marginal state) {
  require(std::isfinite(state.mean) && std::isfinite(state.variance) && state.variance > 0.0,
          "active marginal must be finite and have positive variance");
}

void testTails() {
  for (double initialVariance : {1e-12, 1e6}) {
    for (double t : {10.0, 40.0}) {
      RatingConfig cfg;
      cfg.slope = 1.4;
      cfg.initial_player_variance = initialVariance;
      cfg.initial_side_variance = initialVariance;
      cfg.initial_side_mean = t * std::sqrt(1.0 / (cfg.slope * cfg.slope) + 3.0 * initialVariance);
      const double rareLog = t == 10 ? -53.23128515051247 : -804.6084420137538;
      for (int z : {-1, 1}) {
        IntegratedRating rating(2, cfg);
        const auto p = rating.predict({0, 1, z});
        validateForecast(p);
        near(z == 1 ? p.log_p_b : p.log_p_a, rareLog, 1e-6, "T3 rare log probability");
        rating.observe({0, 1, z}, z == 1 ? 0 : 1);
        requireActive(rating.player(0));
        requireActive(rating.player(1));
        requireActive(rating.side());
        require(rating.side().mean < cfg.initial_side_mean, "upset must reduce the side advantage");
      }
    }
  }

  RatingConfig dominantSide;
  dominantSide.slope = 1e9;
  dominantSide.initial_player_variance = 1e-12;
  dominantSide.initial_side_mean = 1e15;
  dominantSide.initial_side_variance = 1e6;
  IntegratedRating rating(2, dominantSide);
  rating.observe({0, 1, 1}, 0);
  near(rating.side().variance, 2.000002e-12, 1e-20, "dominant side retains conditional variance");
}

template <typename Predict, typename Update>
void checkReplay(IntegratedRating& rating, std::array<TrueSkillRating, 8>& legacy, double unit,
                 const std::vector<Match>& history, Predict predict, Update update) {
  for (const auto& match : history) {
    const Fixture fixture{match.playerA, match.playerB, match.condition};
    auto& first = legacy[fixture.player_a];
    auto& second = legacy[fixture.player_b];
    near(rating.predict(fixture).p_a, predict(first, second, fixture.z), 1e-10,
         "T4/T5 pre-match forecast");
    rating.observe(fixture, match.resultA);
    update(first, second, match.resultA, fixture.z);
    for (int a = 0; a < 8; ++a) {
      const double deviation = legacy[a].sigma / unit;
      checkMarginal(rating.player(a), {(legacy[a].mu - 25.0) / unit, deviation * deviation},
                    1e-10, "T4/T5 player state");
      for (int b = a + 1; b < 8; ++b) {
        for (int z : {-1, 1}) {
          near(rating.predict({a, b, z}).p_a, predict(legacy[a], legacy[b], z), 1e-10,
               "T4/T5 all-pair forecast after observation");
        }
      }
    }
  }
}

void testCompatibility() {
  const auto history = generateMatches({-1.3, -1.1, -0.4, -0.2, 0.1, 0.5, 0.7, 1.6},
                                       20, 10, 1.0, 17, 29, 0.6, 31, true);
  require(history.size() == 80, "compatibility fixture count");
  const double baseUnit = std::sqrt(2.0) * (25.0 / 6.0);

  RatingConfig fixed;
  fixed.mode = SideMode::Fixed;
  fixed.slope = 1.65;
  fixed.initial_side_mean = 0.4;
  fixed.initial_side_variance = 0.0;
  fixed.player_drift_variance = 0.0002;
  IntegratedRating fixedRating(8, fixed);
  std::array<TrueSkillRating, 8> neuralPlayers{};
  const NeuralSkillModel model{WinCurve::Probit, true, fixed.slope, 0.0, fixed.initial_side_mean};
  checkReplay(fixedRating, neuralPlayers, baseUnit, history,
    [&](const auto& a, const auto& b, int z) { return predictNeuralSkill(a, b, z, model); },
    [&](auto& a, auto& b, int y, int z) {
      updateNeuralSkill(a, b, y, z, model);
      checkMarginal(fixedRating.side(), {fixed.initial_side_mean, 0.0}, 0.0, "fixed side");
    });

  for (double slope : {1.0, 1.7}) {
    RatingConfig adaptive;
    adaptive.slope = slope;
    adaptive.initial_side_mean = slope == 1.0 ? 0.0 : 0.23;
    adaptive.player_drift_variance = 0.0002 / (slope * slope);
    IntegratedRating rating(8, adaptive);
    const double unit = baseUnit * slope;
    std::array<TrueSkillRating, 8> players{};
    players.fill({25.0, unit * std::sqrt(adaptive.initial_player_variance)});
    TrueSkillSideEffect side{unit * adaptive.initial_side_mean, unit * std::sqrt(adaptive.initial_side_variance)};
    checkReplay(rating, players, unit, history,
      [&](const auto& a, const auto& b, int z) { return predictTrueSkillWithSide(a, b, side, z); },
      [&](auto& a, auto& b, int y, int z) {
        updateTrueSkillWithSide(a, b, side, y, z);
        const double deviation = side.sigma / unit;
        checkMarginal(rating.side(), {side.mu / unit, deviation * deviation}, 1e-10, "T4/T5 side state");
      });
  }
}

void testInputs() {
  const auto invalid = [](RatingConfig config) {
    rejects<std::invalid_argument>([&] { IntegratedRating rating(2, config); }, "invalid configuration accepted");
  };
  rejects<std::invalid_argument>([] { IntegratedRating rating(1, {}); }, "one player accepted");
  for (auto field : {&RatingConfig::slope, &RatingConfig::initial_player_variance,
                     &RatingConfig::player_drift_variance, &RatingConfig::initial_side_mean,
                     &RatingConfig::initial_side_variance}) {
    for (double value : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
      RatingConfig cfg;
      cfg.*field = value;
      invalid(cfg);
    }
  }
  invalid({0.0, SideMode::Adaptive, 0.0, 0.5, 0.0, 2.0});
  invalid({1.0, SideMode::Adaptive, 0.0, 0.5, -0.1, 2.0});
  invalid({1.0, SideMode::Adaptive, 0.0, 0.5, 0.0, 0.0});
  invalid({1.0, SideMode::Adaptive, 0.0, 0.0});
  invalid({1.0, SideMode::Fixed});
  invalid({1.0, SideMode::Hidden, 0.1, 0.0});
  invalid({1.0, SideMode::Hidden});
  invalid({1.0, SideMode::Fisher, 0.0, 0.0});
  invalid({1.0, static_cast<SideMode>(99)});

  IntegratedRating rating(2, {});
  const auto initial = rating;
  for (Fixture fixture : {Fixture{-1, 1, 1}, Fixture{0, 2, 1}}) {
    rejects<std::out_of_range>([&] { rating.predict(fixture); }, "invalid prediction ID accepted");
    rejects<std::out_of_range>([&] { rating.observe(fixture, 1); }, "invalid observation ID accepted");
  }
  for (Fixture fixture : {Fixture{1, 1, 1}, Fixture{0, 1, 0}, Fixture{0, 1, 2}}) {
    rejects<std::invalid_argument>([&] { rating.predict(fixture); }, "invalid prediction fixture accepted");
    rejects<std::invalid_argument>([&] { rating.observe(fixture, 0); }, "invalid observation fixture accepted");
  }
  rejects<std::out_of_range>([&] { rating.player(-1); }, "invalid state ID accepted");
  rejects<std::invalid_argument>([&] { rating.observe({0, 1, 1}, -1); }, "invalid result accepted");
  checkSameState(rating, initial);

  IntegratedRating hidden(2, {1.0, SideMode::Hidden, 0.0, 0.0});
  rejects<std::invalid_argument>([&] { hidden.predict({0, 1, -1}); }, "Hidden accepted a side");
  hidden.observe({0, 1, 0}, 1);
  require(hidden.predict({0, 1, 0}).p_a > 0.5, "Hidden must learn player skill");
  checkMarginal(hidden.side(), {0, 0}, 0.0, "Hidden side");

  const double largest = std::numeric_limits<double>::max();
  IntegratedRating overflow(2, {1.0, SideMode::Adaptive, 0.0, 0.5, largest, largest});
  const auto before = overflow;
  near(overflow.predict({0, 1, 1}).p_a, 0.5, 1e-15, "prediction must omit drift");
  rejects<std::overflow_error>([&] { overflow.observe({0, 1, 1}, 0); }, "overflowing drift accepted");
  checkSameState(overflow, before);
}

void testConfoundingAndOrder() {
  IntegratedRating forward(4, {}), reversed(4, {});
  for (int i = 0; i < 80; ++i) {
    forward.observe({0, 1, 1}, i < 40);
    reversed.observe({0, 1, 1}, i >= 40);
    if (i == 0) {
      near(forward.player(0).mean / 2.0, forward.side().mean / 0.5, 1e-14,
           "T9 identical evidence direction for skill and side");
    }
  }
  const auto first = forward.predict({0, 1, 1});
  const auto second = reversed.predict({0, 1, 1});
  validateForecast(first);
  validateForecast(second);
  require(std::abs(first.p_a - second.p_a) > 0.01, "T9 opposite observation orders must differ");
  require(forward.side().variance < 0.5, "T9 ADF reduces variance in a confounded fixture");
  for (const auto& p : forward.players()) requireActive({p.mean, p.variance});
  requireActive(forward.side());

  const auto before = forward;
  checkMarginal(forward.player(2), {0, 2}, 0.0, "T9 unplayed component");
  forward.observe({2, 3, 1}, 1);
  checkMarginal(forward.player(0), before.player(0), 0.0, "T9 disconnected A");
  checkMarginal(forward.player(1), before.player(1), 0.0, "T9 disconnected B");
  require(forward.predict({0, 1, 1}).p_a != first.p_a, "T9 shared side affects both components");
  std::cout << "T9 wins-then-losses=" << first.p_a << " losses-then-wins=" << second.p_a
            << " side-variance=" << before.side().variance << '\n';
}

}

int main() {
  try {
    testFirstMatch();
    testSymmetryAndQuadrature();
    testTails();
    testCompatibility();
    testInputs();
    testConfoundingAndOrder();
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
