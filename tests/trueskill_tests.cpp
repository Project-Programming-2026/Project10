#include "project10/io/csv.hpp"
#include "project10/ratings/neuralskillv2.hpp"
#include "project10/ratings/trueskill.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

using namespace project10::ratings;

namespace {

void require(bool condition) {
  if (!condition) throw std::runtime_error("TrueSkillの検証に失敗しました。");
}

void near(double actual, long double expected, long double tolerance = 1e-12L) {
  if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance) {
    throw std::runtime_error("数値が一致しません: " + std::to_string(actual));
  }
}

template <typename Action>
void rejects(Action action) {
  try { action(); } catch (const std::exception&) { return; }
  throw std::runtime_error("不正な入力が拒否されませんでした。");
}

void testRatings() {
  TrueSkillRating a, b;
  near(predictTrueSkill(a, b), 0.5L);
  const long double q = (25.0L / 3) * (25.0L / 3) + (25.0L / 300) * (25.0L / 300);
  const long double c2 = 2 * q + 2 * (25.0L / 6) * (25.0L / 6);
  const long double v = std::sqrt(2 / std::acos(-1.0L));
  updateTrueSkill(a, b, 1);
  near(a.mu, 25 + q / std::sqrt(c2) * v);
  near(b.mu, 25 - q / std::sqrt(c2) * v);
  near(a.sigma, std::sqrt(q * (1 - q / c2 * v * v)));
  near(b.sigma, a.sigma);
  require(predictTrueSkill(a, b) > 0.5);
  near(predictTrueSkill(a, b) + predictTrueSkill(b, a), 1);
  TrueSkillRating x{31, 3}, y{17, 7}, reversedX = x, reversedY = y;
  updateTrueSkill(x, y, 0);
  updateTrueSkill(reversedY, reversedX, 1);
  near(x.mu, reversedX.mu);
  near(y.mu, reversedY.mu);
  near(x.sigma, reversedX.sigma);
  near(y.sigma, reversedY.sigma);
  for (int i = 0; i < 10000; ++i) updateTrueSkill(a, b, i % 3 == 0);
  require(predictTrueSkill(a, b) >= 0 && predictTrueSkill(a, b) <= 1);
  rejects([&] { updateTrueSkill(a, a, 1); });
  rejects([&] { updateTrueSkill(a, b, 2); });
  for (const auto invalid : {TrueSkillRating{0, 0}, TrueSkillRating{0, -1},
        TrueSkillRating{NAN, 1}, TrueSkillRating{0, INFINITY},
        TrueSkillRating{0, std::numeric_limits<double>::max()}}) {
    rejects([&] { predictTrueSkill(invalid, b); });
    auto copy = invalid;
    const auto before = b;
    rejects([&] { updateTrueSkill(copy, b, 1); });
    near(b.mu, before.mu);
    near(b.sigma, before.sigma);
  }
}

std::pair<TrueSkillRating, long double> integratePosterior(
  const TrueSkillRating& a, const TrueSkillRating& b, int result, int steps
) {
  std::array<long double, 3> moments{};
  const long double h = 20.0L / steps;
  const long double noise = std::sqrt(b.sigma * b.sigma + 2 * (25.0L / 6) * (25.0L / 6));
  for (int i = 0; i <= steps; ++i) {
    const long double z = -10 + i * h;
    const long double difference = a.mu + a.sigma * z - b.mu;
    const long double likelihood = std::erfc(-(result ? 1 : -1) * difference /
                                              (noise * std::sqrt(2.0L))) / 2;
    const long double weight = (i == 0 || i == steps) ? 1 : (i % 2 == 0 ? 2 : 4);
    const long double density = weight * std::exp(-z * z / 2) * likelihood;
    moments[0] += density;
    moments[1] += density * z;
    moments[2] += density * z * z;
  }
  const auto mean = moments[1] / moments[0];
  const auto variance = moments[2] / moments[0] - mean * mean;
  return {{static_cast<double>(a.mu + a.sigma * mean),
           static_cast<double>(a.sigma * std::sqrt(variance))},
          moments[0] * h / (3 * std::sqrt(2 * std::acos(-1.0L)))};
}

void testPosterior() {
  for (int result : {0, 1}) {
    const TrueSkillRating initialA{31, 3}, initialB{17, 7};
    const TrueSkillRating priorA{31, std::hypot(3.0, 25.0 / 300)};
    const TrueSkillRating priorB{17, std::hypot(7.0, 25.0 / 300)};
    auto a = initialA, b = initialB;
    updateTrueSkill(a, b, result);
    for (int steps : {4000, 8000}) {
      const auto expectedA = integratePosterior(priorA, priorB, result, steps).first;
      const auto expectedB = integratePosterior(priorB, priorA, 1 - result, steps).first;
      near(a.mu, expectedA.mu, 1e-10L);
      near(a.sigma, expectedA.sigma, 1e-10L);
      near(b.mu, expectedB.mu, 1e-10L);
      near(b.sigma, expectedB.sigma, 1e-10L);
      const auto forecast = integratePosterior(initialA, initialB, 1, steps).second;
      near(predictTrueSkill(initialA, initialB), forecast, 1e-10L);
    }
  }
}

void testSidePosterior() {
  const TrueSkillRating skillA{31, 3}, skillB{17, 7};
  const TrueSkillSideEffect effect{2, 4};
  const double tau = 25.0 / 300;
  const double priorA = std::hypot(skillA.sigma, tau);
  const double priorB = std::hypot(skillB.sigma, tau);
  for (int z : {-1, 1}) {
    for (int result : {0, 1}) {
      auto a = skillA, b = skillB;
      auto side = effect;
      updateTrueSkillWithSide(a, b, side, result, z);
      const auto expectedA = integratePosterior(
        {skillA.mu, priorA}, {skillB.mu - z * effect.mu, std::hypot(priorB, effect.sigma)},
        result, 8000).first;
      const auto expectedB = integratePosterior(
        {skillB.mu, priorB}, {skillA.mu + z * effect.mu, std::hypot(priorA, effect.sigma)},
        1 - result, 8000).first;
      const auto expectedSide = integratePosterior(
        {z * effect.mu, effect.sigma}, {skillB.mu - skillA.mu, std::hypot(priorA, priorB)},
        result, 8000).first;
      near(a.mu, expectedA.mu, 1e-10L);
      near(a.sigma, expectedA.sigma, 1e-10L);
      near(b.mu, expectedB.mu, 1e-10L);
      near(b.sigma, expectedB.sigma, 1e-10L);
      near(side.mu, z * expectedSide.mu, 1e-10L);
      near(side.sigma, expectedSide.sigma, 1e-10L);
      require((side.mu > effect.mu) == ((z == 1) == (result == 1)));
      require(side.sigma < effect.sigma);
    }
    const auto expected = integratePosterior(skillA,
      {skillB.mu - z * effect.mu, std::hypot(skillB.sigma, effect.sigma)}, 1, 8000).second;
    near(predictTrueSkillWithSide(skillA, skillB, effect, z), expected, 1e-10L);
    near(predictTrueSkillWithSide(skillA, skillB, effect, z) +
         predictTrueSkillWithSide(skillB, skillA, effect, -z), 1.0L);
  }
  auto a = skillA, b = skillB;
  auto side = effect;
  rejects([&] { updateTrueSkillWithSide(a, b, side, 1, 0); });
  near(a.mu, skillA.mu);
  near(b.mu, skillB.mu);
  near(side.mu, effect.mu);
}

void testTail() {
  for (const long double y : {9.999L, 10.0L, 10.001L, 20.0L, 1000.0L}) {
    std::array<long double, 3> moments{};
    constexpr int steps = 20000;
    const long double h = 60.0L / steps;
    for (int i = 0; i <= steps; ++i) {
      const long double u = i * h;
      const long double weight = (i == 0 || i == steps) ? 1 : (i % 2 == 0 ? 2 : 4);
      const long double density = weight * std::exp(-u - u * u / (2 * y * y));
      moments[0] += density;
      moments[1] += density * u;
      moments[2] += density * u * u;
    }
    const auto mean = moments[1] / moments[0];
    const auto variance = moments[2] / moments[0] - mean * mean;
    const auto v = y + mean / y;
    const auto w = 1 - variance / (y * y);
    const long double q = (25.0L / 3) * (25.0L / 3) + (25.0L / 300) * (25.0L / 300);
    const long double c2 = 2 * q + 2 * (25.0L / 6) * (25.0L / 6);
    TrueSkillRating a{static_cast<double>(-y * std::sqrt(c2)), 25.0 / 3}, b{0, 25.0 / 3};
    const auto mu = a.mu;
    updateTrueSkill(a, b, 1);
    near(a.mu, mu + q / std::sqrt(c2) * v, 2e-10L);
    near(b.mu, -q / std::sqrt(c2) * v, 2e-10L);
    near(a.sigma, std::sqrt(q * (1 - q / c2 * w)), 2e-10L);
  }
  TrueSkillRating a{-1e10, 1}, b{1e10, 1};
  near(predictTrueSkill(a, b), 0);
  updateTrueSkill(a, b, 1);
  require(std::isfinite(a.mu) && a.sigma > 0 && std::isfinite(a.sigma));
}

void testCsv(const std::filesystem::path& path) {
  const auto write = [&](const std::string& contents) {
    std::ofstream file(path, std::ios::binary);
    file << contents;
  };
  const auto read = [&] { return project10::io::readMatchesCsv(path.string(), 2, 2, 1); };
  const std::string header = "match_id,period_id,player_a,player_b,result_a\n";
  write("match_id,period_id,player_a,player_b,result_a\r\n0,0,0,1,1\r\n1,1,1,0,0\r\n");
  require(read().size() == 2);
  for (const auto& rows : {"0,0,0,1,1\n", "0,0,0,1,1\n0,1,0,1,0\n",
        "1,0,0,1,1\n1,1,0,1,0\n", "0,-1,0,1,1\n", "0,1,0,1,1\n",
        "0,0,0,0,1\n", "0,0,0,2,1\n", "0,0,-1,1,1\n", "0,0,0,1,2\n",
        "0,0,0,1,0.5\n", "0x,0,0,1,1\n", "0,0,0,1,1,\n", "\n",
        "18446744073709551616,0,0,1,1\n", "0,0,0,1,nan\n",
        "0,0,0,1,1\n1,1,0,1,0\n2,2,0,1,0\n"}) {
    write(header + rows);
    rejects(read);
  }
  write("wrong\n0,0,0,1,1\n1,1,0,1,0\n");
  rejects(read);
  std::vector<Match> matches;
  for (int round = 0; round < 5; ++round) {
    for (int a = 0; a < 4; a += 2) {
      matches.push_back({matches.size(), round / 3, a, a + 1, round % 2});
    }
  }
  std::ostringstream output, repeat, prefix;
  writeTrueSkillPredictions(output, 7, 4, 2, matches);
  writeTrueSkillPredictions(repeat, 7, 4, 2, matches);
  require(output.str() == repeat.str());
  writeTrueSkillPredictions(prefix, 7, 4, 2, {matches.begin(), matches.begin() + 4});
  require(output.str().substr(0, prefix.str().size()) == prefix.str());
  write(output.str());
  project10::evaluation::ProbabilityMatrix truth(4, std::vector<double>(4, 0.5));
  project10::evaluation::MseEvaluator evaluator(7, 5, 2, truth);
  project10::io::readPredictionsCsv(path.string(), evaluator);
  require(evaluator.finish().size() == 2);
  for (int i = 0; i < 8; ++i) {
    matches[i].playerA = i < 4 ? 0 : 2;
    matches[i].playerB = i < 4 ? 1 : 3;
  }
  rejects([&] { writeTrueSkillPredictions(repeat, 7, 4, 2, matches); });
  rejects([&] { writeTrueSkillPredictions(repeat, -1, 4, 2, matches); });
  std::ostringstream failed;
  failed.setstate(std::ios::badbit);
  rejects([&] { writeTrueSkillPredictions(failed, 7, 4, 2, {}); });
}

void testNeuralSkill() {
  const NeuralSkillModel neural{WinCurve::Neural, true, 1.4, 0.5, 0.6};
  auto previous = 0.0;
  for (int difference = -24; difference <= 24; ++difference) {
    const double prob = neuralSkillLink(difference, 1, neural);
    require(prob > previous);
    near(prob + neuralSkillLink(-difference, -1, neural), 1);
    previous = prob;
  }
  TrueSkillRating a, b, standardA, standardB;
  updateTrueSkill(standardA, standardB, 1);
  const NeuralSkillModel probit{WinCurve::Probit, false, 1, 0, 0};
  near(predictNeuralSkill(a, b, 1, probit), 0.5L);
  updateNeuralSkill(a, b, 1, 1, probit);
  near(a.mu, standardA.mu);
  near(b.mu, standardB.mu);
  near(a.sigma, standardA.sigma);
  near(b.sigma, standardB.sigma);
  require(predictNeuralSkill(a, b, 1, neural) > predictNeuralSkill(a, b, -1, neural));
  near(predictNeuralSkill(a, b, 1, neural) + predictNeuralSkill(b, a, -1, neural), 1);
  rejects([&] { updateNeuralSkill(a, b, 1, 0, neural); });

  const std::vector<Match> matches{{0, 0, 0, 1, 1, 1}, {1, 0, 2, 3, 0, 1},
                                   {2, 0, 0, 3, 1, -1}, {3, 0, 2, 1, 0, -1}};
  std::ostringstream prefix, full, fitted;
  writeNeuralSkillPredictions(prefix, 1, 4, 1, {matches[0], matches[1]}, neural);
  writeNeuralSkillPredictions(full, 1, 4, 1, matches, neural);
  require(full.str().substr(0, prefix.str().size()) == prefix.str());
  const auto training = fitNeuralSkill(4, matches, WinCurve::Neural, true);
  near(writeNeuralSkillPredictions(fitted, 2, 4, 1, matches, training.model), training.logLoss);

  std::vector<Match> connected{{0, 0, 0, 1, 1}, {1, 0, 2, 3, 1},
                               {2, 0, 1, 2, 1}, {3, 0, 0, 3, 0}};
  const auto compare = [&](UpdateScope scope, const std::vector<double>& weights = {}) {
    std::ostringstream csv;
    writeNeuralSkillPredictions(csv, 1, 4, 2, connected, probit, scope, weights);
    return csv.str();
  };
  const auto pairProbability = [](const std::string& csv) {
    const std::string key = "1,2,0,3,";
    const auto pos = csv.find(key);
    require(pos != std::string::npos);
    return std::stod(csv.substr(pos + key.size()));
  };
  const auto pair = pairProbability(compare(UpdateScope::Pair));
  const auto linked = compare(UpdateScope::Linked);
  require(linked == compare(UpdateScope::Linked, {1, 1, 1, 1}));
  require(linked != compare(UpdateScope::Linked, {1, 1, 2, 1}));
  connected[2].resultA = 0;
  near(pairProbability(compare(UpdateScope::Pair)), pair);
  require(std::abs(pairProbability(compare(UpdateScope::Linked)) - pairProbability(linked)) > 1e-4);
}

void testRankNet() {
  const std::vector<Match> matches{{0, 0, 0, 1, 1, 1}, {1, 0, 2, 3, 0, -1},
                                   {2, 0, 0, 2, 1, 1}, {3, 0, 3, 1, 1, 1}};
  for (bool side : {false, true}) {
    const auto fit = fitRankNet(4, matches, side);
    require(std::isfinite(fit.logLoss) && fit.logLoss < std::log(2.0));
    require(fit.model.usesSide == side);
    std::ostringstream prefix, full, repeated;
    writeRankNetPredictions(prefix, 2, 4, 1, {matches[0], matches[1]}, fit.model);
    near(writeRankNetPredictions(full, 2, 4, 1, matches, fit.model), fit.logLoss);
    const auto refit = fitRankNet(4, matches, side);
    require(refit.model.weights == fit.model.weights);
    writeRankNetPredictions(repeated, 2, 4, 1, matches, refit.model);
    require(full.str().substr(0, prefix.str().size()) == prefix.str());
    require(repeated.str() == full.str());
    require((full.str().find("player_a,player_b,z,") != std::string::npos) == side);
  }
  RankNetModel constant;
  constant.usesSide = true;
  constant.weights.back() = std::log(3.0);
  std::ostringstream probabilities;
  writeRankNetPredictions(probabilities, 2, 4, 1, {matches[0], matches[1]}, constant);
  for (const auto& [condition, expected] : std::array<std::pair<int, long double>, 2>{{{1, 0.75L}, {-1, 0.25L}}}) {
    const auto key = "2,1,0,1," + std::to_string(condition) + ",";
    const auto pos = probabilities.str().find(key);
    require(pos != std::string::npos);
    near(std::stod(probabilities.str().substr(pos + key.size())), expected);
  }
  rejects([&] { fitRankNet(1, matches, false); });
  rejects([&] { fitRankNet(4, {}, false); });
  auto invalid = matches;
  invalid.front().playerB = 0;
  rejects([&] { fitRankNet(4, invalid, false); });
  invalid = matches;
  invalid.front().condition = 0;
  rejects([&] { fitRankNet(4, invalid, true); });
  std::ostringstream rejected;
  constant.weights.front() = std::numeric_limits<double>::quiet_NaN();
  rejects([&] { writeRankNetPredictions(rejected, 2, 4, 1, matches, constant); });
  constant.weights.front() = 0;
  rejects([&] { writeRankNetPredictions(rejected, 2, 4, 0, matches, constant); });
  invalid = matches;
  invalid[1] = {1, 0, 0, 1, 1, 1};
  rejects([&] { writeRankNetPredictions(rejected, 2, 4, 1, invalid, constant); });
  rejected.setstate(std::ios::badbit);
  rejects([&] { writeRankNetPredictions(rejected, 2, 4, 1, matches, constant); });
}

struct ReferenceProjection {
  long double mass, mean, variance;
};

ReferenceProjection integrateNeuralReference(long double center, long double width,
  int sign, const NeuralSkillModel& model, long double importance = 1, int steps = 16000) {
  // 実装のリンク関数・求積関数を使わず、long doubleの複合Simpson則で照合する。
  std::array<long double, 3> moments{};
  const long double h = 64.0L / steps;
  for (int i = 0; i <= steps; ++i) {
    const long double z = -32 + i * h, x = center + width * z;
    const long double score = sign * model.slope * ((1 - model.bend) * x + model.bend * std::tanh(x));
    const long double likelihood = model.curve == WinCurve::Logistic ?
      1 / (1 + std::exp(-score)) : std::erfc(-score / std::sqrt(2.0L)) / 2;
    const long double weight = i == 0 || i == steps ? 1 : (i % 2 == 0 ? 2 : 4);
    const long double density = weight * std::exp(-z * z / 2) * std::pow(likelihood, importance);
    moments[0] += density;
    moments[1] += density * z;
    moments[2] += density * z * z;
  }
  const auto mean = moments[1] / moments[0];
  return {moments[0] * h / (3 * std::sqrt(2 * std::acos(-1.0L))), mean,
          moments[2] / moments[0] - mean * mean};
}

void testNeuralIntegration() {
  const long double noise = std::sqrt(2.0L) * 25 / 6, tau2 = (25.0L / 300) * (25.0L / 300);
  for (double slope : {0.2, 1.0, 2.0, 4.0}) {
    for (double sigma : {1.0, 25.0 / 3, 30.0}) {
      for (double side : {0.0, 3.0}) {
        const TrueSkillRating a{27, sigma}, b{25, sigma};
        const NeuralSkillModel model{WinCurve::Probit, side != 0, slope, 0, side};
        for (int condition : {-1, 1}) {
          const long double center = 2 / noise + condition * side;
          const long double scale = std::sqrt(1 / (slope * slope) + 2 * sigma * sigma / (noise * noise));
          const long double exact = std::erfc(-center / (scale * std::sqrt(2.0L))) / 2;
          near(predictNeuralSkill(a, b, condition, model), exact);
        }
      }
    }
    for (WinCurve curve : {WinCurve::Probit, WinCurve::Logistic, WinCurve::Neural}) {
      for (double bend : {0.0, 0.5, 0.95}) {
        if (curve != WinCurve::Neural && bend != 0) continue;
        const NeuralSkillModel model{curve, true, slope, bend, 0.6};
        const TrueSkillRating initialA{27, 25.0 / 3}, initialB{25, 7};
        const long double center = 2 / noise + model.side;
        const long double qa = initialA.sigma * initialA.sigma + tau2;
        const long double qb = initialB.sigma * initialB.sigma + tau2;
        const long double total = std::sqrt(qa + qb);
        for (int steps : {8000, 16000}) {
          const auto forecast = integrateNeuralReference(center,
            std::hypot(initialA.sigma, initialB.sigma) / noise, 1, model, 1, steps);
          near(predictNeuralSkill(initialA, initialB, 1, model), forecast.mass, 1e-10L);
          near(predictNeuralSkill(initialA, initialB, 1, model) +
               predictNeuralSkill(initialB, initialA, -1, model), 1, 1e-11L);
          for (int result : {0, 1}) {
            auto a = initialA, b = initialB;
            const auto posterior = integrateNeuralReference(center, total / noise,
              result ? 1 : -1, model, 1, steps);
            updateNeuralSkill(a, b, result, 1, model);
            near(a.mu, initialA.mu + qa / total * posterior.mean, 1e-9L);
            near(b.mu, initialB.mu - qb / total * posterior.mean, 1e-9L);
            near(a.sigma, std::sqrt(qa * (qb + qa * posterior.variance) / (qa + qb)), 1e-9L);
            near(b.sigma, std::sqrt(qb * (qa + qb * posterior.variance) / (qa + qb)), 1e-9L);
          }
        }
      }
    }
  }
  for (WinCurve curve : {WinCurve::Probit, WinCurve::Logistic, WinCurve::Neural}) {
    const NeuralSkillModel model{curve, true, 4, curve == WinCurve::Neural ? 0.95 : 0, 0.6};
    const long double q = (25.0L / 3) * (25.0L / 3) + tau2, total = std::sqrt(2 * q);
    for (double weight : {0.25, 2.0, 4.0}) {
      const auto posterior = integrateNeuralReference(model.side, total / noise, -1, model, weight);
      const auto expected = integrateNeuralReference(
        total * posterior.mean / noise + model.side,
        total * std::sqrt(posterior.variance) / noise, 1, model);
      std::ostringstream csv;
      const auto loss = writeNeuralSkillPredictions(csv, 1, 2, 1, {{0, 0, 0, 1, 0, 1}},
        model, UpdateScope::Linked, {weight});
      const auto key = csv.str().find("1,1,0,1,1,");
      require(key != std::string::npos);
      near(std::stod(csv.str().substr(key + 10)), expected.mass, 1e-10L);
      const auto prior = integrateNeuralReference(model.side, std::sqrt(2.0L) * 25 / 3 / noise, -1, model);
      near(loss, -std::log(prior.mass), 1e-10L);
    }
    // 起こりにくい観測でも、対数での尺度化と積分範囲の拡張を確認する。
    TrueSkillRating a{-120, 25.0 / 3}, b{0, 7};
    const auto reference = integrateNeuralReference(-120 / noise + model.side,
      std::hypot(a.sigma, b.sigma) / noise, 1, model);
    near(std::log(predictNeuralSkill(a, b, 1, model)), std::log(reference.mass), 1e-9L);
  }
  const std::vector<Match> matches{{0, 0, 0, 1, 1, 1}, {1, 0, 0, 1, 0, -1}};
  for (WinCurve curve : {WinCurve::Probit, WinCurve::Logistic, WinCurve::Neural}) {
    const auto fit = fitNeuralSkill(2, matches, curve, true);
    TrueSkillRating a, b;
    long double loss = 0;
    for (const auto& match : matches) {
      const long double center = (a.mu - b.mu) / noise + match.condition * fit.model.side;
      const auto forecast = integrateNeuralReference(center, std::hypot(a.sigma, b.sigma) / noise,
        match.resultA ? 1 : -1, fit.model);
      loss -= std::log(forecast.mass);
      const long double qa = a.sigma * a.sigma + tau2, qb = b.sigma * b.sigma + tau2;
      const long double total = std::sqrt(qa + qb);
      const auto post = integrateNeuralReference(center, total / noise, match.resultA ? 1 : -1, fit.model);
      a = {static_cast<double>(a.mu + qa / total * post.mean),
           static_cast<double>(std::sqrt(qa * (qb + qa * post.variance) / (qa + qb)))};
      b = {static_cast<double>(b.mu - qb / total * post.mean),
           static_cast<double>(std::sqrt(qb * (qa + qb * post.variance) / (qa + qb)))};
    }
    near(fit.logLoss, loss / matches.size(), 1e-10L);
  }
}

}

int main(int argc, char** argv) {
  try {
    require(argc == 2);
    std::filesystem::create_directories(argv[1]);
    testRatings();
    testPosterior();
    testSidePosterior();
    testTail();
    testCsv(std::filesystem::path(argv[1]) / "trueskill-unit.csv");
    testNeuralSkill();
    testRankNet();
    testNeuralIntegration();
    std::cout << "TrueSkillの数値・CSV検証に成功しました。\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
