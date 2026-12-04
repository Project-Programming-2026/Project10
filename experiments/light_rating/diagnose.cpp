// Glickoが全履歴推定より劣る原因を、1つずつ変えた変種で切り分ける診断用プログラム。
// 使い方：diagnose runディレクトリ
// 評価時点（各人10試合ごと）ごとに、全組の予測勝率と真の勝率のMSEを出す（定義は正式な評価と同じ。
// 正式なGlickoと全履歴推定については、project10_evaluateの値と一致することを確かめた）。
//   Glicko        正式なGlicko（初期RD 250・rd_growth 5、期間10試合）
//   SelfGlicko    同じ式をGlicko-2尺度で書き直したもの（Glickoと一致することの確認用）
//   Iterated      1人ずつの更新を、相手を期間開始時に固定したまま収束までニュートン法で解く
//   TrueOpponent  相手のレートを真の値（1.7/√2·θ、RD 0）に置き換える。推定器には使えない診断用の理想条件
//   PeriodJoint   期間内の対戦を同時に推定する（同じ期間の相手の更新も反映する）
//   WholeHistory  全履歴推定（事前分布のRD 210、収束まで）
// 潜在能力は真の勝率の計算と、TrueOpponentの相手のレートにだけ使う。
#include "project10/io/config.hpp"
#include "project10/io/csv.hpp"
#include "project10/ratings/glicko.hpp"
#include "project10/ratings/whole_history.hpp"
#include "project10/simulation/win_probability.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
namespace pr = project10::ratings;

namespace {

constexpr double scaleFactor = 173.7178;  // レート尺度とGlicko-2尺度の比
constexpr double pi = 3.14159265358979323846;

double logistic(double x) { return 1.0 / (1.0 + std::exp(-x)); }
double gFactor(double phi) { return 1.0 / std::sqrt(1.0 + 3.0 * phi * phi / (pi * pi)); }  // Glickoのg

// Glicko-2尺度の平均μとRD φ。
struct State {
  std::vector<double> mu;
  std::vector<double> phi;
};

using Adjacency = std::vector<std::vector<std::pair<int, double>>>;  // 各人の（相手, 自分のスコア）

Adjacency adjacency(int n, const std::vector<Match>& games) {
  Adjacency adj(static_cast<std::size_t>(n));
  for (const Match& match : games) {
    adj[match.playerA].push_back({match.playerB, static_cast<double>(match.resultA)});
    adj[match.playerB].push_back({match.playerA, 1.0 - match.resultA});
  }
  return adj;
}

enum class Variant { Plain, Iterated, TrueOpponent };

// Glicko（初代）の1期間分の更新をGlicko-2尺度で行う。φ0は初期RD（上限）、cはrd_growth。
void glickoPeriod(State& state, const Adjacency& adj, double phi0, double c, Variant variant,
                  const std::vector<double>& trueRatings) {
  const auto n = state.mu.size();
  State onset = state;
  for (std::size_t i = 0; i < n; i++) onset.phi[i] = std::min(std::hypot(onset.phi[i], c), phi0);
  for (std::size_t i = 0; i < n; i++) {
    state.mu[i] = onset.mu[i];
    state.phi[i] = onset.phi[i];
    if (adj[i].empty()) continue;
    double mu = onset.mu[i];
    double information = 0.0;
    const int iterations = variant == Variant::Iterated ? 100 : 1;
    for (int iteration = 0; iteration < iterations; iteration++) {
      double gradient = -(mu - onset.mu[i]) / (onset.phi[i] * onset.phi[i]);
      information = 1.0 / (onset.phi[i] * onset.phi[i]);
      for (const auto& [j, score] : adj[i]) {
        const bool exact = variant == Variant::TrueOpponent;
        const double opponent = exact ? trueRatings[j] : onset.mu[j];
        const double g = exact ? 1.0 : gFactor(onset.phi[j]);
        const double expected = logistic(g * (mu - opponent));
        gradient += g * (score - expected);
        information += g * g * expected * (1.0 - expected);
      }
      const double step = gradient / information;
      mu += step;
      if (std::abs(step) < 1e-12) break;
    }
    state.mu[i] = mu;
    state.phi[i] = std::sqrt(1.0 / information);
  }
}

// 期間内の対戦を、期間開始時の各人の正規分布を事前分布として同時に推定する（Gauss–Seidel法で収束まで）。
void jointPeriod(State& state, const Adjacency& adj) {
  const auto n = state.mu.size();
  std::vector<double> x = state.mu;
  for (int sweep = 0;; sweep++) {
    if (sweep == 100000) throw std::runtime_error("PeriodJoint did not converge");
    double largest = 0.0;
    for (std::size_t i = 0; i < n; i++) {
      const double prior = 1.0 / (state.phi[i] * state.phi[i]);
      double gradient = -(x[i] - state.mu[i]) * prior;
      double information = prior;
      for (const auto& [j, score] : adj[i]) {
        const double expected = logistic(x[i] - x[j]);
        gradient += score - expected;
        information += expected * (1.0 - expected);
      }
      x[i] += gradient / information;
      largest = std::max(largest, std::abs(gradient / information));
    }
    if (largest < 1e-10) break;
  }
  for (std::size_t i = 0; i < n; i++) {
    double information = 1.0 / (state.phi[i] * state.phi[i]);
    for (const auto& [j, score] : adj[i]) {
      const double expected = logistic(x[i] - x[j]);
      information += expected * (1.0 - expected);
    }
    state.mu[i] = x[i];
    state.phi[i] = std::sqrt(1.0 / information);
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 2) throw std::invalid_argument("usage: diagnose RUN_DIR");
    const fs::path dir = argv[1];
    const auto config = project10::io::loadSimulationConfigFile(dir / "config.json");
    const int n = config.numPlayers;
    constexpr int period = 10;
    if (config.ratingPeriodMatchesPerPlayer != period) throw std::invalid_argument("period must be 10");
    const auto theta = project10::io::readLatentParametersCsv((dir / "latent_parameters.csv").string(), n);
    const auto matches = project10::io::readMatchesCsv((dir / "matches.csv").string(), n, config.matchesPerPlayer,
                                                       config.ratingPeriodMatchesPerPlayer);
    std::vector<double> truth;
    for (int a = 0; a < n; a++)
      for (int b = a + 1; b < n; b++) truth.push_back(project10::simulation::winProbability(theta[a], theta[b], config.winModel));
    const auto mse = [&](const State& s) {
      double sum = 0.0;
      std::size_t index = 0;
      for (int a = 0; a < n; a++)
        for (int b = a + 1; b < n; b++, index++) {
          const double p = logistic(gFactor(std::hypot(s.phi[a], s.phi[b])) * (s.mu[a] - s.mu[b]));
          sum += (p - truth[index]) * (p - truth[index]);
        }
      return sum / static_cast<double>(truth.size());
    };
    // プロビットの勝率Φ((θa − θb)/√2)を、Glicko-2尺度のロジスティックで近似したときのレート。
    std::vector<double> trueRatings(static_cast<std::size_t>(n));
    for (int i = 0; i < n; i++) trueRatings[i] = 1.7 / std::sqrt(2.0) * theta[i];

    const double phi0 = 250.0 / scaleFactor;
    const double c = 5.0 / scaleFactor;
    const State initial{std::vector<double>(n, 0.0), std::vector<double>(n, phi0)};
    State self = initial, iterated = initial, trueOpponent = initial, joint = initial;
    auto glicko = initializeGlickoStates(n, 1500.0, 250.0);
    pr::WholeHistoryEstimator wholeHistory(n, 210.0);
    const std::size_t perPeriod = static_cast<std::size_t>(period) * n / 2;
    std::printf("matches_per_player,Glicko,SelfGlicko,Iterated,TrueOpponent,PeriodJoint,WholeHistory\n");
    for (std::size_t begin = 0; begin < matches.size(); begin += perPeriod) {
      const std::vector<Match> chunk(matches.begin() + begin, matches.begin() + begin + perPeriod);
      const auto adj = adjacency(n, chunk);
      glicko = updateGlickoPeriod(glicko, chunk, 250.0, 5.0);
      glickoPeriod(self, adj, phi0, c, Variant::Plain, trueRatings);
      glickoPeriod(iterated, adj, phi0, c, Variant::Iterated, trueRatings);
      glickoPeriod(trueOpponent, adj, phi0, c, Variant::TrueOpponent, trueRatings);
      jointPeriod(joint, adj);
      wholeHistory.addMatches(chunk);
      const auto& estimates = wholeHistory.refit();
      State official{std::vector<double>(n), std::vector<double>(n)};
      State whole = official;
      for (int i = 0; i < n; i++) {
        official.mu[i] = (glicko[i].rating - 1500.0) / scaleFactor;
        official.phi[i] = glicko[i].rd / scaleFactor;
        whole.mu[i] = (estimates[i].rating - 1500.0) / scaleFactor;
        whole.phi[i] = estimates[i].ratingDeviation / scaleFactor;
      }
      std::printf("%zu,%.10f,%.10f,%.10f,%.10f,%.10f,%.10f\n", (begin + perPeriod) * 2 / n, mse(official), mse(self),
                  mse(iterated), mse(trueOpponent), mse(joint), mse(whole));
    }
  } catch (const std::exception& error) {
    std::fprintf(stderr, "error: %s\n", error.what());
    return 1;
  }
  return 0;
}
