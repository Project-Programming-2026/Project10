#include "project10/ratings/trueskill.hpp"
#include "project10/io/csv.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <stdexcept>

namespace project10::ratings {
namespace {

constexpr double beta = 25.0 / 6.0;
constexpr double tau = 25.0 / 300.0;

void validate(const TrueSkillRating& rating) {
  if (!std::isfinite(rating.mu) || !std::isfinite(rating.sigma) || rating.sigma <= 0.0) {
    throw std::invalid_argument("TrueSkillの平均・標準偏差が不正です。");
  }
}

void validateSide(const TrueSkillSideEffect& side, int condition) {
  if (!std::isfinite(side.mu) || !std::isfinite(side.sigma) || side.sigma <= 0.0 ||
      (condition != -1 && condition != 1)) {
    throw std::invalid_argument("TrueSkillの先手効果または先後の指定が不正です。");
  }
}

double normalCdf(double x) {
  return 0.5 * std::erfc(-x / std::sqrt(2.0));
}

void updateRatings(TrueSkillRating& a, TrueSkillRating& b, int resultA,
                   TrueSkillSideEffect* side, int condition) {
  validate(a);
  validate(b);
  if (&a == &b || (resultA != 0 && resultA != 1)) {
    throw std::invalid_argument("TrueSkillは1対1・引き分けなしの対戦に限定しています。");
  }
  const double qa = a.sigma * a.sigma + tau * tau;
  const double qb = b.sigma * b.sigma + tau * tau;
  const double qSide = side ? side->sigma * side->sigma : 0.0;
  const double sideMean = side ? condition * side->mu : 0.0;
  const double c2 = qa + qb + 2.0 * beta * beta + qSide;
  const double c = std::sqrt(c2);
  const double sign = resultA == 1 ? 1.0 : -1.0;
  const double t = sign * (a.mu - b.mu + sideMean) / c;
  if (!std::isfinite(c2) || !std::isfinite(t)) {
    throw std::overflow_error("TrueSkillの更新が数値範囲を超えました。");
  }
  double v;
  double w;
  if (t < -10.0) {
    const double y = -t;
    double fraction = 0.0;
    for (int k = 80; k >= 1; --k) fraction = k / (y + fraction);
    v = y + fraction;
    w = v * fraction;
  } else {
    v = std::exp(-0.5 * t * t) / std::sqrt(2.0 * std::acos(-1.0)) / normalCdf(t);
    w = v * (v + t);
  }
  w = std::clamp(w, 0.0, 1.0);
  const TrueSkillRating nextA{a.mu + sign * qa / c * v,
                              std::sqrt(qa * (1.0 - qa / c2 * w))};
  const TrueSkillRating nextB{b.mu - sign * qb / c * v,
                              std::sqrt(qb * (1.0 - qb / c2 * w))};
  validate(nextA);
  validate(nextB);
  if (side) {
    const TrueSkillSideEffect nextSide{
      side->mu + sign * condition * qSide / c * v,
      std::sqrt(qSide * (1.0 - qSide / c2 * w))
    };
    validateSide(nextSide, condition);
    *side = nextSide;
  }
  a = nextA;
  b = nextB;
}

double predict(const TrueSkillRating& a, const TrueSkillRating& b,
               double sideMean, double sideVariance) {
  validate(a);
  validate(b);
  const double variance = a.sigma * a.sigma + b.sigma * b.sigma + 2.0 * beta * beta + sideVariance;
  const double t = (a.mu - b.mu + sideMean) / std::sqrt(variance);
  if (!std::isfinite(variance) || !std::isfinite(t)) {
    throw std::overflow_error("TrueSkillの予測が数値範囲を超えました。");
  }
  return normalCdf(t);
}

void writePredictions(
  std::ostream& output, std::ostream* effectTrace, int runID, int numPlayers, int interval,
  const std::vector<Match>& matches, std::ostream* online
) {
  if (runID < 0 || numPlayers < 2 || numPlayers % 2 != 0 || interval <= 0) {
    throw std::invalid_argument("TrueSkillの予測設定が不正です。");
  }
  std::vector<TrueSkillRating> players(numPlayers);
  std::vector<std::uint64_t> counts(numPlayers, 0);
  const auto gamesPerRound = static_cast<std::uint64_t>(numPlayers / 2);
  const auto checkpoint = gamesPerRound * interval;
  output.imbue(std::locale::classic());
  output << "run_id,matches_per_player,player_a,player_b"
         << (effectTrace ? ",z" : "") << ",predicted_p_a_wins\n"
         << std::setprecision(std::numeric_limits<double>::max_digits10);
  TrueSkillSideEffect side;
  const auto trace = [&](std::uint64_t totalGames) {
    const double p = normalCdf(side.mu / std::hypot(std::sqrt(2.0) * beta, side.sigma));
    *effectTrace << runID << ',' << totalGames << ',' << side.mu << ',' << side.sigma << ',' << p << '\n';
  };
  if (effectTrace) {
    effectTrace->imbue(std::locale::classic());
    *effectTrace << "run_id,total_games,effect_mu,effect_sigma,p_first_when_skills_equal\n"
                 << std::setprecision(std::numeric_limits<double>::max_digits10);
    trace(0);
  }
  if (online) io::writeFixtureForecastHeader(*online);
  std::uint64_t processed = 0;
  for (const auto& match : matches) {
    if (match.playerA < 0 || match.playerB < 0 || match.playerA >= numPlayers ||
        match.playerB >= numPlayers) {
      throw std::invalid_argument("未知のプレイヤーIDです。");
    }
    auto& a = players[match.playerA];
    auto& b = players[match.playerB];
    if (online) {
      const auto p = predictTrueSkillWithSide(a, b, side, match.condition);
      const auto q = predictTrueSkillWithSide(b, a, side, -match.condition);
      constexpr auto smallest = std::numeric_limits<double>::min();
      io::writeFixtureForecast(*online, runID, match, match.condition,
        {p, std::log(std::max(p, smallest)), std::log(std::max(q, smallest))});
    }
    if (effectTrace) {
      updateTrueSkillWithSide(a, b, side, match.resultA, match.condition);
    } else {
      updateTrueSkill(a, b, match.resultA);
    }
    ++counts[match.playerA];
    ++counts[match.playerB];
    ++processed;
    if (effectTrace && processed % gamesPerRound == 0) trace(processed);
    if (processed % checkpoint != 0) continue;
    const auto expected = processed / gamesPerRound;
    if (!std::all_of(counts.begin(), counts.end(), [expected](auto n) { return n == expected; })) {
      throw std::invalid_argument("評価時点で各人の対戦数が揃っていません。");
    }
    for (int a = 0; a < numPlayers; ++a) {
      for (int b = a + 1; b < numPlayers; ++b) {
        if (effectTrace) {
          for (int condition : {1, -1}) {
            output << runID << ',' << expected << ',' << a << ',' << b << ',' << condition << ','
                   << predictTrueSkillWithSide(players[a], players[b], side, condition) << '\n';
          }
        } else {
          output << runID << ',' << expected << ',' << a << ',' << b << ','
                 << predictTrueSkill(players[a], players[b]) << '\n';
        }
      }
    }
  }
  if (!output || (effectTrace && !*effectTrace) || (online && !*online)) {
    throw std::runtime_error("TrueSkillのCSVへの書き込みに失敗しました。");
  }
}

}

void updateTrueSkill(TrueSkillRating& a, TrueSkillRating& b, int resultA) {
  updateRatings(a, b, resultA, nullptr, 0);
}

double predictTrueSkill(const TrueSkillRating& a, const TrueSkillRating& b) {
  return predict(a, b, 0.0, 0.0);
}

void updateTrueSkillWithSide(TrueSkillRating& a, TrueSkillRating& b, TrueSkillSideEffect& side,
                            int resultA, int condition) {
  validateSide(side, condition);
  updateRatings(a, b, resultA, &side, condition);
}

double predictTrueSkillWithSide(const TrueSkillRating& a, const TrueSkillRating& b,
                                const TrueSkillSideEffect& side, int condition) {
  validateSide(side, condition);
  return predict(a, b, condition * side.mu, side.sigma * side.sigma);
}

void writeTrueSkillPredictions(
  std::ostream& output, int runID, int numPlayers, int interval, const std::vector<Match>& matches
) {
  writePredictions(output, nullptr, runID, numPlayers, interval, matches, nullptr);
}

void writeTrueSkillWithSidePredictions(
  std::ostream& output, std::ostream& effectTrace, int runID, int numPlayers, int interval,
  const std::vector<Match>& matches, std::ostream* online
) {
  writePredictions(output, &effectTrace, runID, numPlayers, interval, matches, online);
}

}
