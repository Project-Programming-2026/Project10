#include "project10/ratings/integrated_side.hpp"
#include "project10/simulation/probit.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>

namespace {

using project10::ratings::FisherConfig;
using project10::ratings::FisherState;
using project10::ratings::FisherStep;
using project10::ratings::calculateSideFisherStep;
using project10::ratings::updateSideFisher;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

template <typename Action>
void rejects(Action action) {
  try {
    action();
  } catch (const std::invalid_argument&) {
    return;
  }
  throw std::runtime_error("std::invalid_argumentが送出されませんでした");
}

double normalPdf(double x) {
  return std::exp(-0.5 * x * x) / std::sqrt(2.0 * std::acos(-1.0));
}

double normalCdf(double x) {
  return 0.5 * std::erfc(-x / std::sqrt(2.0));
}

// 1. 基本モデル（仕様書 3.3 節）の T1 独立検算
void testBaseModelT1() {
  constexpr double tol = 1e-11;
  const double vi = 2.0, vj = 2.0, vh = 0.5;
  const double c = std::sqrt(1.0 + vi + vj + vh);
  const double L = normalPdf(0.0) / normalCdf(0.0);
  const double W = L * L;
  const double miNext = vi * L / c;
  const double mhNext = vh * L / c;

  require(std::abs(normalCdf(0.0) - 0.5) < tol, "T1 pre-match p must be 0.5");
  require(std::abs(miNext - 0.680438239729) < tol, "T1 m_i mismatch");
  require(std::abs(mhNext - 0.170109559932) < tol, "T1 m_h mismatch");
  require(std::abs((vi - (vi / c) * (vi / c) * W) - 1.537003801914) < tol, "T1 v_i mismatch");
  require(std::abs((vj - (vj / c) * (vj / c) * W) - 1.537003801914) < tol, "T1 v_j mismatch");
  require(std::abs((vh - (vh / c) * (vh / c) * W) - 0.471062737620) < tol, "T1 v_h mismatch");
}

// 2. 手計算・有限差分での勾配照合・期待情報量の一致確認
void testHandCalculationAndFiniteDifference() {
  constexpr double tol = 1e-12;
  const double pi = std::acos(-1.0);

  // u = 0, c = 2.0, z = +1, y = 1: p = 0.5, g = sqrt(2 / pi) / 2, I = 1 / (2 * pi)
  const FisherStep step0 = calculateSideFisherStep(0.0, 2.0, 1, 1);
  const double expectedG = std::sqrt(2.0 / pi) / 2.0;
  const double expectedI = 1.0 / (2.0 * pi);
  require(std::abs(step0.p_a - 0.5) < tol, "p_a at u=0 must be 0.5");
  require(std::abs(step0.gradient - expectedG) < tol, "Hand-calculated gradient mismatch");
  require(std::abs(step0.information - expectedI) < tol, "Hand-calculated information mismatch");

  const FisherConfig cfg;
  const FisherState next = updateSideFisher({0.2, 10.0}, 0.0, 2.0, 1, 1, cfg);
  const double expectedInfo = 10.0 + expectedI;
  const double expectedMean = 0.2 + expectedG / (expectedInfo + cfg.ridge);
  require(std::abs(next.information - expectedInfo) < tol, "Updated information mismatch");
  require(std::abs(next.mean - expectedMean) < tol, "Updated mean mismatch");

  // 有限差分で勾配 g を照合（h を少しだけ動かしたときの log 勝率の傾き）
  struct Case { double u; double c; int z; int y; };
  const std::vector<Case> cases = {
    {0.0, 2.0, 1, 1}, {1.3, 1.7, 1, 0}, {-2.5, 1.2, -1, 1}, {0.8, 2.5, -1, 0},
  };
  constexpr double eps = 1e-6;
  for (const auto& tc : cases) {
    const FisherStep step = calculateSideFisherStep(tc.u, tc.c, tc.z, tc.y);
    auto logLik = [&](double dh) {
      const double s = (tc.u + tc.z * dh) / tc.c;
      return std::log((tc.y == 1) ? normalCdf(s) : normalCdf(-s));
    };
    const double numericG = (logLik(eps) - logLik(-eps)) / (2.0 * eps);
    require(std::abs(step.gradient - numericG) < 1e-7 * (1.0 + std::abs(numericG)),
            "Gradient must match finite difference");

    // 期待情報量 I_t = p * g(y=1)^2 + (1 - p) * g(y=0)^2 の一致確認
    const FisherStep win = calculateSideFisherStep(tc.u, tc.c, tc.z, 1);
    const FisherStep loss = calculateSideFisherStep(tc.u, tc.c, tc.z, 0);
    const double expectedInfoFromG =
      win.p_a * win.gradient * win.gradient + (1.0 - win.p_a) * loss.gradient * loss.gradient;
    require(std::abs(step.information - expectedInfoFromG) < 1e-11, "Information must equal E[g^2]");
  }
}

// 3. 更新の向き・選手入れ替え対称性・z=0 不変性・上限クリップの確認
void testDirectionSymmetryZeroAndClipping() {
  constexpr double tol = 1e-12;
  const FisherState init{0.0, 10.0};
  const FisherConfig cfg;

  require(updateSideFisher(init, 0.3, 1.8, 1, 1, cfg).mean > init.mean, "A first-mover win must increase h");
  require(updateSideFisher(init, 0.3, 1.8, -1, 0, cfg).mean > init.mean, "B first-mover win must increase h");
  require(updateSideFisher(init, 0.3, 1.8, 1, 0, cfg).mean < init.mean, "A first-mover loss must decrease h");
  require(updateSideFisher(init, 0.3, 1.8, -1, 1, cfg).mean < init.mean, "B first-mover loss must decrease h");

  const FisherState normal = updateSideFisher({0.15, 12.0}, 0.9, 1.6, 1, 1, cfg);
  const FisherState swapped = updateSideFisher({0.15, 12.0}, -0.9, 1.6, -1, 0, cfg);
  require(std::abs(normal.mean - swapped.mean) < tol && std::abs(normal.information - swapped.information) < tol,
          "Swapping A/B view must produce identical update");

  FisherConfig forgetCfg = cfg;
  forgetCfg.rho = 0.9;
  const FisherState unchanged = updateSideFisher({0.4, 15.0}, 1.2, 1.5, 0, 1, forgetCfg);
  require(unchanged.mean == 0.4 && unchanged.information == 15.0, "z = 0 must leave state unchanged");

  FisherConfig clipCfg = cfg;
  clipCfg.max_step = 0.02;
  clipCfg.max_abs_side = 0.5;
  require(std::abs(updateSideFisher({0.0, 1.0}, -5.0, 1.0, 1, 1, clipCfg).mean - 0.02) < tol, "Positive step clip");
  require(std::abs(updateSideFisher({0.0, 1.0}, 5.0, 1.0, 1, 0, clipCfg).mean + 0.02) < tol, "Negative step clip");
  require(std::abs(updateSideFisher({0.495, 1.0}, -5.0, 1.0, 1, 1, clipCfg).mean - 0.5) < tol, "Side range clip");
}

// 4. 情報量の正値性・非減少性・忘却係数と初期値 H_0 の感度確認
void testInformationBehavior() {
  FisherState noForget{0.0, 10.0}, withForget{0.0, 10.0};
  const FisherConfig pureCfg;
  FisherConfig forgetCfg;
  forgetCfg.rho = 0.9995;

  for (int m = 0; m < 200; ++m) {
    const double u = (m % 5 - 2) * 0.4;
    const int z = (m % 2 == 0) ? 1 : -1;
    const int y = (z == 1) ? 1 : 0;
    const double prevInfo = noForget.information;
    noForget = updateSideFisher(noForget, u, 1.8, z, y, pureCfg);
    withForget = updateSideFisher(withForget, u, 1.8, z, y, forgetCfg);
    require(noForget.information > 0.0 && withForget.information > 0.0, "Information must stay positive");
    require(noForget.information >= prevInfo, "Information with rho=1 must be non-decreasing");
  }
  require(withForget.information < noForget.information, "rho < 1 must keep information smaller");
  require(updateSideFisher({0.0, 5.0}, 0.0, 2.0, 1, 1, pureCfg).mean >
          updateSideFisher({0.0, 20.0}, 0.0, 2.0, 1, 1, pureCfg).mean,
          "Smaller initial H_0 must move side mean faster");
}

// 5. 大差の試合（裾 ±10, ±40 や極端な c）で NaN / Inf を出さないことの確認
void testExtremeTails() {
  const FisherConfig cfg;
  const FisherState old{0.0, 10.0};
  for (double s : {-40.0, -10.0, 10.0, 40.0}) {
    for (double c : {1e-6, 1.0, 1e3}) {
      for (int z : {-1, 1}) {
        for (int y : {0, 1}) {
          const FisherStep step = calculateSideFisherStep(s * c, c, z, y);
          require(std::isfinite(step.p_a) && step.p_a >= 0.0 && step.p_a <= 1.0, "Tail p_a invalid");
          require(std::isfinite(step.gradient) && std::isfinite(step.information) && step.information >= 0.0,
                  "Tail step invalid");
          const FisherState next = updateSideFisher(old, s * c, c, z, y, cfg);
          require(std::isfinite(next.mean) && std::abs(next.mean) <= cfg.max_abs_side, "Tail mean invalid");
          require(std::isfinite(next.information) && next.information >= old.information, "Tail H_t invalid");
        }
      }
    }
  }
}

// 6. 合成対戦での Fixed / Bayesian / Fisher 比較（仕様書 9.4 節）
// 注: calculateWinProbability(..., 1.0) はノイズ標準偏差 sqrt(2) を使うため、
//     傾き 1.0 の推定器では B = 1.0 に対する先手効果の目安は 1 / sqrt(2) ≒ 0.707 となる。
void testFixedBayesianFisherComparison() {
  struct Player { double m; double v; };
  struct Summary { double finalSide; double meanLogLoss; };

  // 0: Fixed, 1: Bayesian, 2: Fisher (rho=1.0), 3: Fisher (rho=0.9995)
  auto runScenario = [](double trueSideB, double initialSide) {
    constexpr int numPlayers = 100, rounds = 50;
    std::mt19937_64 abilityRng(2026120601ULL), matchRng(2026120602ULL);
    std::normal_distribution<double> abilityDist(0.0, 1.0);
    std::bernoulli_distribution sideDist(0.5);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    std::vector<double> theta(numPlayers);
    for (double& val : theta) val = abilityDist(abilityRng);

    std::vector<std::vector<Player>> players(4, std::vector<Player>(numPlayers, {0.0, 2.0}));
    double sideMean[4] = {initialSide, initialSide, initialSide, initialSide}, bayesSideVar = 0.5;
    FisherState fisherPure{initialSide, 10.0}, fisherForget{initialSide, 10.0};
    const FisherConfig pureCfg;
    FisherConfig forgetCfg;
    forgetCfg.rho = 0.9995;
    double totalLoss[4] = {0.0, 0.0, 0.0, 0.0};
    int matchCount = 0;
    std::vector<int> order(numPlayers);
    std::iota(order.begin(), order.end(), 0);

    for (int r = 0; r < rounds; ++r) {
      std::shuffle(order.begin(), order.end(), matchRng);
      for (int idx = 0; idx < numPlayers; idx += 2) {
        const int a = order[idx], b = order[idx + 1], z = sideDist(matchRng) ? 1 : -1;
        const int y = (uni(matchRng) < calculateWinProbability(theta[a] + trueSideB * z, theta[b], 1.0)) ? 1 : 0;
        const double sign = (y == 1) ? 1.0 : -1.0;
        ++matchCount;
        for (int m = 0; m < 4; ++m) {
          const Player oldA = players[m][a], oldB = players[m][b];
          const double vh = (m == 1) ? bayesSideVar : 0.0;
          const double u = oldA.m - oldB.m + z * sideMean[m];
          const double c = std::sqrt(1.0 + oldA.v + oldB.v + z * z * vh);
          const double t = sign * u / c;
          const double pOutcome = std::clamp(normalCdf(t), 1e-15, 1.0);
          totalLoss[m] += -std::log(pOutcome);
          const double L = normalPdf(t) / pOutcome, W = std::clamp(L * (L + t), 0.0, 1.0);
          players[m][a] = {oldA.m + sign * oldA.v * L / c, oldA.v - (oldA.v / c) * (oldA.v / c) * W};
          players[m][b] = {oldB.m - sign * oldB.v * L / c, oldB.v - (oldB.v / c) * (oldB.v / c) * W};
          if (m == 1) {
            sideMean[1] += sign * z * vh * L / c;
            bayesSideVar -= (z * vh / c) * (z * vh / c) * W;
          } else if (m == 2) {
            fisherPure = updateSideFisher(fisherPure, u, c, z, y, pureCfg);
            sideMean[2] = fisherPure.mean;
          } else if (m == 3) {
            fisherForget = updateSideFisher(fisherForget, u, c, z, y, forgetCfg);
            sideMean[3] = fisherForget.mean;
          }
        }
      }
    }
    std::vector<Summary> out;
    for (int m = 0; m < 4; ++m) {
      require(std::isfinite(sideMean[m]) && std::isfinite(totalLoss[m]), "Comparison run non-finite");
      out.push_back({sideMean[m], totalLoss[m] / static_cast<double>(matchCount)});
    }
    return out;
  };

  const auto resB1 = runScenario(1.0, 0.0);
  require(resB1[1].finalSide > 0.3 && resB1[2].finalSide > 0.3 && resB1[3].finalSide > 0.3,
          "Bayesian and Fisher must learn positive h when B=1.0");
  require(resB1[2].meanLogLoss < resB1[0].meanLogLoss && resB1[3].meanLogLoss < resB1[0].meanLogLoss,
          "Fisher must beat Fixed(h=0) in Log Loss when B=1.0");

  const auto resB0 = runScenario(0.0, 0.8);
  require(std::abs(resB0[1].finalSide) < 0.25 && std::abs(resB0[2].finalSide) < 0.25 &&
          std::abs(resB0[3].finalSide) < 0.25, "Bayesian and Fisher must adapt h toward 0 when B=0.0");
  require(resB0[2].meanLogLoss < resB0[0].meanLogLoss && resB0[3].meanLogLoss < resB0[0].meanLogLoss,
          "Fisher must beat Fixed(h=0.8) in Log Loss when B=0.0");
}

// 7. 異常系（不正な入力・設定の拒否）
void testInvalidInputs() {
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  constexpr double inf = std::numeric_limits<double>::infinity();
  const FisherState ok{0.0, 10.0};
  const FisherConfig cfg;

  for (double bad : {nan, inf}) rejects([&] { (void)calculateSideFisherStep(bad, 1.0, 1, 1); });
  for (double badC : {0.0, -1.0, nan}) rejects([&] { (void)calculateSideFisherStep(0.0, badC, 1, 1); });
  for (int badZ : {-2, 2}) rejects([&] { (void)calculateSideFisherStep(0.0, 1.0, badZ, 1); });
  for (int badY : {-1, 2}) rejects([&] { (void)calculateSideFisherStep(0.0, 1.0, 1, badY); });
  rejects([&] { (void)updateSideFisher({nan, 10.0}, 0.0, 1.0, 1, 1, cfg); });
  for (double badH : {0.0, -1.0, inf}) rejects([&] { (void)updateSideFisher({0.0, badH}, 0.0, 1.0, 1, 1, cfg); });
  rejects([&] { (void)updateSideFisher(ok, 0.0, -1.0, 0, 1, cfg); });
  rejects([&] { (void)updateSideFisher(ok, 0.0, 1.0, 0, 2, cfg); });
  auto rejectCfg = [&](auto mutate) {
    FisherConfig bad = cfg;
    mutate(bad);
    rejects([&] { (void)updateSideFisher(ok, 0.0, 1.0, 1, 1, bad); });
  };
  for (double badRho : {0.0, 1.01, nan}) rejectCfg([&](FisherConfig& c) { c.rho = badRho; });
  rejectCfg([](FisherConfig& c) { c.ridge = 0.0; });
  rejectCfg([](FisherConfig& c) { c.learning_rate = 0.0; });
  for (double badStep : {0.0, inf}) rejectCfg([&](FisherConfig& c) { c.max_step = badStep; });
  rejectCfg([](FisherConfig& c) { c.max_abs_side = 0.0; });
}

}  // namespace

int main() {
  try {
    testBaseModelT1();
    testHandCalculationAndFiniteDifference();
    testDirectionSymmetryZeroAndClipping();
    testInformationBehavior();
    testExtremeTails();
    testFixedBayesianFisherComparison();
    testInvalidInputs();
    std::cout << "integrated_side単体確認に成功しました" << std::endl;
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "テスト失敗: " << error.what() << std::endl;
    return 1;
  }
}
