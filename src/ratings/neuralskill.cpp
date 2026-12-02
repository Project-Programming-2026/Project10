#include "project10/ratings/neuralskillv2.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <numeric>
#include <optional>
#include <random>
#include <stdexcept>

namespace project10::ratings {
namespace {

constexpr double beta = 25.0 / 6.0;
constexpr double tau = 25.0 / 300.0;
const double matchNoise = std::sqrt(2.0) * beta;
const double logSqrtTwoPi = 0.5 * std::log(2.0 * std::acos(-1.0));

void validateModel(const NeuralSkillModel& model) {
  if (!(model.slope >= 0.2 && model.slope <= 4.0) ||
      !(model.bend >= 0.0 && model.bend <= 0.95) || !(std::abs(model.side) <= 3.0) ||
      (model.curve != WinCurve::Neural && model.bend != 0.0) ||
      (!model.usesSide && model.side != 0.0)) {
    throw std::invalid_argument("NeuralSkillのモデル設定が不正です。");
  }
}

double score(double x, const NeuralSkillModel& model) {
  return model.slope * (model.bend == 0.0 ? x :
    (1.0 - model.bend) * x + model.bend * std::tanh(x));
}

double cdf(double t, WinCurve curve) {
  if (curve == WinCurve::Logistic) {
    const double ratio = std::exp(-std::abs(t));
    return (t >= 0.0 ? 1.0 : ratio) / (1.0 + ratio);
  }
  return 0.5 * std::erfc(-t / std::sqrt(2.0));
}

double logCdf(double t, WinCurve curve) {
  if (curve == WinCurve::Logistic) return std::min(t, 0.0) - std::log1p(std::exp(-std::abs(t)));
  if (t >= -10.0) return std::log(cdf(t, curve));
  const double y = -t;
  double fraction = 0.0;
  for (int k = 80; k >= 1; --k) fraction = k / (y + fraction);
  return -0.5 * t * t - logSqrtTwoPi - std::log(y + fraction);
}

double location(const TrueSkillRating& a, const TrueSkillRating& b, int condition,
                const NeuralSkillModel& model) {
  if (model.usesSide && condition != -1 && condition != 1) {
    throw std::invalid_argument("NeuralSkillの先後は±1で指定してください。");
  }
  const double center = (a.mu - b.mu) / matchNoise + condition * model.side;
  if (!std::isfinite(center)) throw std::overflow_error("NeuralSkillの実力差が数値範囲を超えました。");
  return center;
}

struct Projection {
  double logMass;
  double mean;
  double variance;
};

using Moments = std::array<double, 3>;

template <typename Function>
Moments adaptiveIntegral(const Function& density, double low, double high, int depth = 24) {
  // Gauss 7点とKronrod 15点で、事後分布の3つのモーメントを照合する。
  constexpr std::array<double, 8> nodes{{0, .20778495500789847, .40584515137739717,
    .58608723546769113, .74153118559939444, .86486442335976907,
    .94910791234275852, .99145537112081264}};
  constexpr std::array<double, 8> kronrod{{.20948214108472783, .20443294007529889,
    .19035057806478541, .16900472663926790, .14065325971552592,
    .10479001032225018, .06309209262997855, .022935322010529225}};
  constexpr std::array<double, 4> gauss{{.41795918367346939, .38183005050511894,
    .27970539148927667, .12948496616886969}};
  const double middle = low + (high - low) / 2, half = (high - low) / 2;
  Moments fine{}, coarse{};
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    const auto left = density(middle - half * nodes[i]);
    const auto right = i == 0 ? Moments{} : density(middle + half * nodes[i]);
    for (std::size_t j = 0; j < fine.size(); ++j) {
      const double value = half * (left[j] + right[j]);
      fine[j] += kronrod[i] * value;
      if (i % 2 == 0) coarse[j] += gauss[i / 2] * value;
    }
  }
  bool converged = true;
  for (std::size_t j = 0; j < fine.size(); ++j) {
    converged &= std::isfinite(fine[j]) &&
      std::abs(fine[j] - coarse[j]) <= 1e-11 * (fine[0] + std::abs(fine[j])) + 1e-300;
  }
  if (converged) return fine;
  if (depth == 0 || middle == low || middle == high) {
    throw std::runtime_error("NeuralSkillの数値積分が収束しません。");
  }
  auto result = adaptiveIntegral(density, low, middle, depth - 1);
  const auto right = adaptiveIntegral(density, middle, high, depth - 1);
  for (std::size_t j = 0; j < result.size(); ++j) result[j] += right[j];
  return result;
}

Projection integrate(double center, double width, int sign, const NeuralSkillModel& model,
                     double importance = 1.0) {
  if (importance == 1.0 && model.curve != WinCurve::Logistic && model.bend == 0.0) {
    // ガウス分布の畳み込みと、片側観測に対する正規分布のモーメントを使う。
    const double scale = std::hypot(1.0 / model.slope, width);
    const double t = sign * center / scale, ratio = width / scale;
    double v, w;
    if (t < -10.0) {
      double fraction = 0.0;
      for (int k = 80; k >= 1; --k) fraction = k / (-t + fraction);
      v = -t + fraction;
      w = v * fraction;
    } else {
      v = std::exp(-0.5 * t * t - logSqrtTwoPi - logCdf(t, WinCurve::Probit));
      w = v * (v + t);
    }
    return {logCdf(t, WinCurve::Probit), sign * ratio * v,
            1.0 - ratio * ratio * std::clamp(w, 0.0, 1.0)};
  }
  // 敗北を勝利へ反転し、尤度をzの単調増加関数に揃える。
  center *= sign;
  const auto logDensity = [&](double z) {
    return -0.5 * z * z + importance * logCdf(score(center + width * z, model), model.curve);
  };
  // 観測確率がアンダーフローする場合も、密度を対数で尺度化する。
  double upper = 1.0;
  while (logDensity(upper) > logDensity(upper / 2)) {
    upper *= 2;
    if (upper > 65536) throw std::runtime_error("NeuralSkillの積分範囲が大きすぎます。");
  }
  double low = 0, high = upper;
  for (int i = 0; i < 80; ++i) {
    const double left = low + (high - low) / 3, right = high - (high - low) / 3;
    if (logDensity(left) < logDensity(right)) low = left;
    else high = right;
  }
  const double origin = (low + high) / 2, logScale = logDensity(origin);
  const auto density = [&](double z) -> Moments {
    const double value = std::exp(logDensity(z) - logScale), d = z - origin;
    return {value, value * d, value * d * d};
  };
  low = -12;
  high = std::max(12.0, upper + 12);
  if (high > 65536) throw std::runtime_error("NeuralSkillの積分範囲が大きすぎます。");
  for (int attempt = 0; attempt < 20; ++attempt) {
    // 1刻みで初期分割し、曲線の中心と尺度を求めた位置でも区切る。
    std::vector<double> cuts{low, high, origin};
    const double transition = -center / width;
    if (transition > low && transition < high) cuts.push_back(transition);
    for (double z = low + 1; z < high; z += 1) cuts.push_back(z);
    std::sort(cuts.begin(), cuts.end());
    Moments moments{};
    for (std::size_t i = 1; i < cuts.size(); ++i) {
      if (cuts[i] == cuts[i - 1]) continue;
      const auto part = adaptiveIntegral(density, cuts[i - 1], cuts[i]);
      for (std::size_t j = 0; j < moments.size(); ++j) moments[j] += part[j];
    }
    const double logMass = std::log(moments[0]) + logScale - logSqrtTwoPi;
    // 尤度の単調性と正規分布の裾から、除外した質量・モーメントの上界を求める。
    const double margin = std::log(4 * (1 + origin * origin + low * low + high * high));
    const double leftTail = logCdf(low, WinCurve::Probit) +
      importance * logCdf(score(center + width * low, model), model.curve);
    const double rightTail = logCdf(-high, WinCurve::Probit);
    if (std::isfinite(logMass) && std::max(leftTail, rightTail) + margin < logMass + std::log(5e-13)) {
      const double mean = moments[1] / moments[0];
      const double variance = moments[2] / moments[0] - mean * mean;
      if (!(variance > 0) || !std::isfinite(variance)) break;
      return {logMass, sign * (origin + mean), variance};
    }
    low -= 4;
    high += std::max(4.0, high / 4);
    if (high > 65536) break;
  }
  throw std::runtime_error("NeuralSkillの数値積分の精度を確保できません。");
}

void validateRating(const TrueSkillRating& rating) {
  if (!std::isfinite(rating.mu) || !(rating.sigma > 0) ||
      !std::isfinite(rating.sigma * rating.sigma)) {
    throw std::invalid_argument("NeuralSkillの実力分布が不正です。");
  }
}

double forecast(const TrueSkillRating& a, const TrueSkillRating& b, int sign, int condition,
                const NeuralSkillModel& model) {
  const double width = std::hypot(a.sigma, b.sigma) / matchNoise;
  return integrate(location(a, b, condition, model), width, sign, model).logMass;
}

void observe(TrueSkillRating& a, TrueSkillRating& b, int sign, int condition,
             const NeuralSkillModel& model) {
  const double qa = a.sigma * a.sigma + tau * tau;
  const double qb = b.sigma * b.sigma + tau * tau;
  const double total = std::sqrt(qa + qb);
  const auto [mass, mean, variance] = integrate(
    location(a, b, condition, model), total / matchNoise, sign, model);
  const TrueSkillRating nextA{a.mu + qa / total * mean, std::sqrt(qa * (qb + qa * variance) / (qa + qb))};
  const TrueSkillRating nextB{b.mu - qb / total * mean, std::sqrt(qb * (qa + qb * variance) / (qa + qb))};
  validateRating(nextA);
  validateRating(nextB);
  a = nextA;
  b = nextB;
}

void validateMatch(const Match& match, int size, bool usesSide) {
  if (match.playerA < 0 || match.playerB < 0 || match.playerA >= size || match.playerB >= size ||
      match.playerA == match.playerB || (match.resultA != 0 && match.resultA != 1) ||
      (usesSide && match.condition != 1 && match.condition != -1)) {
    throw std::invalid_argument("NeuralSkillの対戦データが不正です。");
  }
}

double replayMatch(std::vector<TrueSkillRating>& players, const Match& match, const NeuralSkillModel& model) {
  auto& a = players[match.playerA];
  auto& b = players[match.playerB];
  const int sign = match.resultA == 1 ? 1 : -1;
  const double loss = -forecast(a, b, sign, match.condition, model);
  observe(a, b, sign, match.condition, model);
  return loss;
}

class LinkedRatings {
public:
  explicit LinkedRatings(int size) : ratings_(size), partner_(size, -1), covariance_(size) {}

  double forecast(int a, int b, int sign, int condition, const NeuralSkillModel& model) const {
    const auto& first = ratings_[a];
    const auto& second = ratings_[b];
    const double variance = first.sigma * first.sigma + second.sigma * second.sigma - 2.0 * between(a, b);
    return integrate(location(first, second, condition, model), std::sqrt(variance) / matchNoise,
                     sign, model).logMass;
  }

  void update(const Match& match, const NeuralSkillModel& model, double importance) {
    const int a = match.playerA, b = match.playerB;
    const int oldA = partner_[a], oldB = partner_[b];
    const double qa = ratings_[a].sigma * ratings_[a].sigma + tau * tau;
    const double qb = ratings_[b].sigma * ratings_[b].sigma + tau * tau;
    const double shared = between(a, b);
    const double sd = std::sqrt(qa + qb - 2.0 * shared);
    const auto projection = integrate(location(ratings_[a], ratings_[b], match.condition, model),
                                      sd / matchNoise, match.resultA == 1 ? 1 : -1, model, importance);
    const double varianceChange = projection.variance - 1.0;
    const std::array<int, 4> affected{{a, b, oldA == b ? -1 : oldA, oldB == a ? -1 : oldB}};
    const std::array<double, 4> coefficients{{
      (qa - shared) / sd, (shared - qb) / sd, covariance_[a] / sd, -covariance_[b] / sd
    }};
    std::array<TrueSkillRating, 4> posterior{};
    for (std::size_t i = 0; i < affected.size(); ++i) {
      const int id = affected[i];
      if (id < 0) continue;
      const auto& before = ratings_[id];
      const double prior = i == 0 ? qa : (i == 1 ? qb : before.sigma * before.sigma);
      const double c = coefficients[i];
      posterior[i] = {before.mu + c * projection.mean,
                      std::sqrt(prior + c * c * varianceChange)};
      validateRating(posterior[i]);
    }
    const double bound = posterior[0].sigma * posterior[1].sigma * (1.0 - 1e-12);
    const double newCovariance = std::clamp(
      shared + coefficients[0] * coefficients[1] * varianceChange, -bound, bound);
    for (std::size_t i = 0; i < affected.size(); ++i) {
      const int id = affected[i];
      if (id < 0) continue;
      ratings_[id] = posterior[i];
      partner_[id] = -1;
      covariance_[id] = 0.0;
    }
    partner_[a] = b;
    partner_[b] = a;
    covariance_[a] = covariance_[b] = newCovariance;
  }

private:
  double between(int a, int b) const { return partner_[a] == b ? covariance_[a] : 0.0; }

  std::vector<TrueSkillRating> ratings_;
  std::vector<int> partner_;
  std::vector<double> covariance_;
};

}

double neuralSkillLink(double skillDifference, int condition, const NeuralSkillModel& model) {
  validateModel(model);
  return cdf(score(location({skillDifference, 1}, {0, 1}, condition, model), model), model.curve);
}

double predictNeuralSkill(const TrueSkillRating& a, const TrueSkillRating& b,
                         int condition, const NeuralSkillModel& model) {
  validateModel(model);
  validateRating(a);
  validateRating(b);
  return std::clamp(std::exp(forecast(a, b, 1, condition, model)), 0.0, 1.0);
}

void updateNeuralSkill(TrueSkillRating& a, TrueSkillRating& b, int resultA,
                       int condition, const NeuralSkillModel& model) {
  validateModel(model);
  validateRating(a);
  validateRating(b);
  if (&a == &b || (resultA != 0 && resultA != 1)) {
    throw std::invalid_argument("NeuralSkillは1対1・引き分けなしの対戦に限定しています。");
  }
  observe(a, b, resultA == 1 ? 1 : -1, condition, model);
}

NeuralSkillFit fitNeuralSkill(int numPlayers, const std::vector<Match>& matches,
                            WinCurve curve, bool usesSide) {
  if (numPlayers < 2 || matches.empty()) throw std::invalid_argument("NeuralSkillの学習データが空です。");
  for (const auto& match : matches) validateMatch(match, numPlayers, usesSide);
  const auto loss = [&](const NeuralSkillModel& model) {
    std::vector<TrueSkillRating> players(numPlayers);
    double total = 0.0;
    for (const auto& match : matches) total += replayMatch(players, match, model);
    return total / matches.size();
  };
  NeuralSkillModel model{curve, usesSide, curve == WinCurve::Logistic ? 1.7 : 1.0, 0.0, 0.0};
  double best = loss(model);
  for (double step : {0.30, 0.15, 0.075, 0.0375, 0.01875}) {
    for (int pass = 0; pass < 3; ++pass) {
      const auto bestBeforePass = best;
      const auto tryCoordinate = [&](double NeuralSkillModel::* field, double low, double high) {
        const auto start = model;
        for (double direction : {-1.0, 1.0}) {
          auto trial = start;
          trial.*field = std::clamp(trial.*field + direction * step, low, high);
          if (trial.*field == start.*field) continue;
          const double objective = loss(trial);
          if (objective < best - 1e-10) {
            best = objective;
            model = trial;
          }
        }
      };
      tryCoordinate(&NeuralSkillModel::slope, 0.2, 4.0);
      if (curve == WinCurve::Neural) tryCoordinate(&NeuralSkillModel::bend, 0.0, 0.95);
      if (usesSide) tryCoordinate(&NeuralSkillModel::side, -3.0, 3.0);
      if (best == bestBeforePass) break;
    }
  }
  return {model, best};
}

double writeNeuralSkillPredictions(std::ostream& output, int runID, int numPlayers, int interval,
                                   const std::vector<Match>& matches, const NeuralSkillModel& model,
                                   UpdateScope scope, const std::vector<double>& weights) {
  validateModel(model);
  if (runID < 0 || numPlayers < 2 || numPlayers % 2 != 0 || interval <= 0 || matches.empty()) {
    throw std::invalid_argument("NeuralSkillの予測設定が不正です。");
  }
  if (!weights.empty() && (scope != UpdateScope::Linked || weights.size() != matches.size() ||
      !std::all_of(weights.begin(), weights.end(), [](double value) { return value > 0 && value <= 4; }))) {
    throw std::invalid_argument("NeuralSkillの試合の重みが不正です。");
  }
  std::optional<LinkedRatings> linked;
  if (scope == UpdateScope::Linked) linked.emplace(numPlayers);
  std::vector<TrueSkillRating> players(numPlayers);
  std::vector<std::uint64_t> counts(numPlayers);
  const auto checkpoint = static_cast<std::uint64_t>(numPlayers / 2) * interval;
  output.imbue(std::locale::classic());
  output << "run_id,matches_per_player,player_a,player_b"
         << (model.usesSide ? ",z" : "") << ",predicted_p_a_wins\n"
         << std::setprecision(std::numeric_limits<double>::max_digits10);
  std::uint64_t processed = 0;
  double loss = 0.0;
  for (const auto& match : matches) {
    validateMatch(match, numPlayers, model.usesSide);
    if (linked) {
      loss -= linked->forecast(match.playerA, match.playerB, match.resultA == 1 ? 1 : -1,
                               match.condition, model);
      linked->update(match, model, weights.empty() ? 1.0 : weights[processed]);
    } else {
      loss += replayMatch(players, match, model);
    }
    ++counts[match.playerA];
    ++counts[match.playerB];
    if (++processed % checkpoint != 0) continue;
    const auto expected = processed / (numPlayers / 2);
    if (!std::all_of(counts.begin(), counts.end(), [expected](auto n) { return n == expected; })) {
      throw std::invalid_argument("評価時点で各人の対戦数が揃っていません。");
    }
    for (int a = 0; a < numPlayers; ++a) {
      for (int b = a + 1; b < numPlayers; ++b) {
        for (int condition : {1, -1}) {
          output << runID << ',' << expected << ',' << a << ',' << b << ',';
          if (model.usesSide) output << condition << ',';
          const double prediction = linked ? linked->forecast(a, b, 1, condition, model)
            : forecast(players[a], players[b], 1, condition, model);
          output << std::clamp(std::exp(prediction), 0.0, 1.0) << '\n';
          if (!model.usesSide) break;
        }
      }
    }
  }
  if (!output) throw std::runtime_error("NeuralSkillの予測CSVを書き込めません。");
  return loss / matches.size();
}

namespace {
namespace ranknet {

using Features = std::array<double, RankNetModel::inputs>;
using Weights = decltype(RankNetModel{}.weights);
constexpr int sideIndex = RankNetModel::units * RankNetModel::stride;

struct Player {
  TrueSkillRating rating;
  int matches = 0;
  int wins = 0;

  Features features() const {
    const double count = matches;
    return {(2.0 * wins - count) / (count + 2.0), count / (count + 20.0),
            (rating.mu - 25.0) / (25.0 / 3.0), rating.sigma / (25.0 / 3.0) - 1.0};
  }
};

struct Example {
  Features first, second;
  int outcome;
  int condition;
};

void validate(const Match& match, int size, bool usesSide) {
  if (match.playerA < 0 || match.playerA >= size || match.playerB < 0 || match.playerB >= size ||
      match.playerA == match.playerB || (match.resultA != 0 && match.resultA != 1) ||
      (usesSide && match.condition != 1 && match.condition != -1)) {
    throw std::invalid_argument("RankNetの対戦データが不正です。");
  }
}

void observe(Player& a, Player& b, int outcome) {
  updateTrueSkill(a.rating, b.rating, outcome);
  a.wins += outcome;
  b.wins += 1 - outcome;
  ++a.matches;
  ++b.matches;
}

double score(const Features& features, const Weights& weights, Weights* derivatives = nullptr) {
  double result = 0.0;
  for (int unit = 0; unit < RankNetModel::units; ++unit) {
    const int offset = unit * RankNetModel::stride;
    const auto bias = offset + RankNetModel::inputs;
    const auto output = bias + 1;
    double value = weights[bias];
    for (int j = 0; j < RankNetModel::inputs; ++j) value += weights[offset + j] * features[j];
    const double activation = std::tanh(value);
    result += weights[output] * activation;
    if (derivatives) {
      const double factor = weights[output] * (1.0 - activation * activation);
      for (int j = 0; j < RankNetModel::inputs; ++j) (*derivatives)[offset + j] = factor * features[j];
      (*derivatives)[bias] = factor;
      (*derivatives)[output] = activation;
    }
  }
  return result;
}

double prob(double logit) {
  const double ratio = std::exp(-std::abs(logit));
  return (logit >= 0.0 ? 1.0 : ratio) / (1.0 + ratio);
}

double loss(double logit, int outcome) {
  const double signedLogit = outcome == 1 ? logit : -logit;
  return std::max(-signedLogit, 0.0) + std::log1p(std::exp(-std::abs(signedLogit)));
}

}
}

RankNetFit fitRankNet(int numPlayers, const std::vector<Match>& matches, bool usesSide) {
  if (numPlayers < 2 || matches.empty()) throw std::invalid_argument("RankNetの学習データが空です。");
  std::vector<ranknet::Player> players(numPlayers);
  std::vector<ranknet::Example> train;
  train.reserve(matches.size());
  for (const auto& match : matches) {
    ranknet::validate(match, numPlayers, usesSide);
    auto& a = players[match.playerA];
    auto& b = players[match.playerB];
    train.push_back({a.features(), b.features(),
                     match.resultA, usesSide ? match.condition : 0});
    ranknet::observe(a, b, match.resultA);
  }

  RankNetModel model{{}, usesSide};
  std::mt19937_64 rng(20261125);
  std::uniform_real_distribution<double> uniform(-0.25, 0.25);
  for (int i = 0; i < ranknet::sideIndex; ++i) model.weights[i] = uniform(rng);
  ranknet::Weights momentum{}, squared{};
  std::vector<std::size_t> indices(train.size());
  std::iota(indices.begin(), indices.end(), 0);
  constexpr std::size_t batchSize = 128;
  double firstDecay = 1.0, secondDecay = 1.0;
  for (int epoch = 0; epoch < 30; ++epoch) {
    std::shuffle(indices.begin(), indices.end(), rng);
    const double rate = epoch < 18 ? 0.008 : 0.004;
    for (std::size_t begin = 0; begin < indices.size(); begin += batchSize) {
      const std::size_t end = std::min(begin + batchSize, indices.size());
      ranknet::Weights gradient{};
      for (std::size_t i = begin; i < end; ++i) {
        const auto& example = train[indices[i]];
        ranknet::Weights first{}, second{};
        const double a = ranknet::score(example.first, model.weights, &first);
        const double b = ranknet::score(example.second, model.weights, &second);
        const double error = ranknet::prob(a - b + example.condition * model.weights[ranknet::sideIndex]) - example.outcome;
        for (int j = 0; j < ranknet::sideIndex; ++j) gradient[j] += error * (first[j] - second[j]);
        gradient[ranknet::sideIndex] += error * example.condition;
      }
      firstDecay *= 0.9;
      secondDecay *= 0.999;
      for (std::size_t j = 0; j < gradient.size(); ++j) {
        const double value = gradient[j] / static_cast<double>(end - begin) + 1e-5 * model.weights[j];
        momentum[j] = 0.9 * momentum[j] + 0.1 * value;
        squared[j] = 0.999 * squared[j] + 0.001 * value * value;
        model.weights[j] -= rate * (momentum[j] / (1.0 - firstDecay)) /
          (std::sqrt(squared[j] / (1.0 - secondDecay)) + 1e-8);
      }
    }
  }
  double sum = 0.0;
  for (const auto& row : train) {
    const double logit = ranknet::score(row.first, model.weights) - ranknet::score(row.second, model.weights) +
                         row.condition * model.weights[ranknet::sideIndex];
    sum += ranknet::loss(logit, row.outcome);
  }
  return {model, sum / train.size()};
}

double writeRankNetPredictions(std::ostream& output, int runID, int numPlayers, int interval,
                              const std::vector<Match>& matches, const RankNetModel& model) {
  if (runID < 0 || numPlayers < 2 || numPlayers % 2 != 0 || interval <= 0 || matches.empty() ||
      !std::all_of(model.weights.begin(), model.weights.end(), [](double value) { return std::isfinite(value); })) {
    throw std::invalid_argument("RankNetの予測設定が不正です。");
  }
  std::vector<ranknet::Player> players(numPlayers);
  const auto checkpoint = static_cast<std::uint64_t>(numPlayers / 2) * interval;
  output.imbue(std::locale::classic());
  output << "run_id,matches_per_player,player_a,player_b"
         << (model.usesSide ? ",z" : "") << ",predicted_p_a_wins\n"
         << std::setprecision(std::numeric_limits<double>::max_digits10);
  const double side = model.usesSide ? model.weights[ranknet::sideIndex] : 0.0;
  double sum = 0.0;
  std::uint64_t processed = 0;
  for (const auto& match : matches) {
    ranknet::validate(match, numPlayers, model.usesSide);
    auto& a = players[match.playerA];
    auto& b = players[match.playerB];
    const double logit = ranknet::score(a.features(), model.weights) -
      ranknet::score(b.features(), model.weights) + match.condition * side;
    sum += ranknet::loss(logit, match.resultA);
    ranknet::observe(a, b, match.resultA);
    if (++processed % checkpoint != 0) continue;
    const auto expected = static_cast<int>(processed / (numPlayers / 2));
    std::vector<double> scores;
    scores.reserve(numPlayers);
    for (const auto& player : players) {
      if (player.matches != expected) throw std::invalid_argument("評価時点で各人の対戦数が揃っていません。");
      scores.push_back(ranknet::score(player.features(), model.weights));
    }
    for (int i = 0; i < numPlayers; ++i) {
      for (int j = i + 1; j < numPlayers; ++j) {
        for (int condition : {1, -1}) {
          output << runID << ',' << expected << ',' << i << ',' << j << ',';
          if (model.usesSide) output << condition << ',';
          output << ranknet::prob(scores[i] - scores[j] + condition * side) << '\n';
          if (!model.usesSide) break;
        }
      }
    }
  }
  if (!output) throw std::runtime_error("RankNetの予測CSVを書き込めません。");
  return sum / matches.size();
}

}
