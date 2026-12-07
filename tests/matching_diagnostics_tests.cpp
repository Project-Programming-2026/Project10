#include "project10/evaluation/matching_diagnostics.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using project10::evaluation::MatchingDiagnostics;
using project10::evaluation::diagnoseMatching;

namespace {

int failures = 0;

void expect(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

void expectRow(const MatchingDiagnostics& actual, const MatchingDiagnostics& expected,
  const std::string& label) {
  const auto near = [](double a, double b) { return std::abs(a - b) <= 1e-12; };
  expect(actual.round == expected.round && actual.components == expected.components &&
    actual.maxComponent == expected.maxComponent &&
    near(actual.meanUniqueOpponents, expected.meanUniqueOpponents) &&
    near(actual.repeatRate, expected.repeatRate) &&
    near(actual.meanAbsSideImbalance, expected.meanAbsSideImbalance), label);
}

void expectRejected(const std::function<void()>& action, const std::string& message) {
  try {
    action();
  } catch (const std::invalid_argument&) {
    return;
  }
  expect(false, message);
}

// 対戦の組（A, B, z）を並べた順にmatch_idを振る。勝敗は指標に使わない。
std::vector<Match> history(const std::vector<std::vector<int>>& pairs) {
  std::vector<Match> matches;
  for (const auto& pair : pairs) {
    matches.push_back({matches.size(), 0, pair[0], pair[1], 1, pair[2]});
  }
  return matches;
}

// 4人・3ラウンドの手計算例。2ラウンド目で(1,2)が加わり1成分になり、
// 3ラウンド目は向きを逆にした(1,0)と(3,2)の再戦になる。
std::vector<Match> fourPlayers() {
  return history({{0, 1, 1}, {2, 3, 1},
                  {1, 2, 1}, {3, 0, -1},
                  {1, 0, -1}, {3, 2, 1}});
}

void handCalculatedFourPlayers() {
  const auto rows = diagnoseMatching(fourPlayers(), 4, 1);
  expect(rows.size() == 3, "4人の例は1ラウンドごとに3行");
  if (rows.size() != 3) return;
  // 先後の差（先手−後手）: 1ラウンド後 (+1,−1,+1,−1)、2ラウンド後 (+2,0,0,−2)、
  // 3ラウンド後 (+3,−1,−1,−1)。
  expectRow(rows[0], {1, 2, 2, 1.0, 0.0, 1.0}, "4人の例: 1ラウンド後は2成分");
  expectRow(rows[1], {2, 1, 4, 2.0, 0.0, 1.0}, "4人の例: (1,2)の追加で1成分");
  expectRow(rows[2], {3, 1, 4, 2.0, 2.0 / 6.0, 1.5}, "4人の例: 逆向きの再戦も既出ペア");
}

void knownRematchesAndInterval() {
  // 6人・4ラウンド。2ラウンド目と4ラウンド目は全試合が再戦。
  const auto matches = history({{0, 1, 1}, {2, 3, 1}, {4, 5, 1},
                                {1, 0, 1}, {3, 2, 1}, {5, 4, 1},
                                {0, 2, 1}, {1, 4, 1}, {3, 5, 1},
                                {0, 1, 1}, {2, 3, 1}, {4, 5, 1}});
  const auto rows = diagnoseMatching(matches, 6, 2);
  expect(rows.size() == 2, "評価間隔2なら2・4ラウンド目の2行");
  if (rows.size() != 2) return;
  // 2ラウンド目は全員が同じ相手と先後を入れ替えて再戦したので、先後の差は全員0。
  expectRow(rows[0], {2, 3, 2, 1.0, 0.5, 0.0}, "再戦の例: 2ラウンド後");
  // 4ラウンド後の先後の差は (+2,0,0,0,0,−2)。
  expectRow(rows[1], {4, 1, 6, 2.0, 0.5, 4.0 / 6.0}, "再戦の例: 4ラウンド後");

  const auto partial = diagnoseMatching(matches, 6, 3);
  expect(partial.size() == 1 && partial[0].round == 3, "端数のラウンドは行に含めない");
}

void sideReversal() {
  const auto original = diagnoseMatching(fourPlayers(), 4, 1);
  // 同じ試合をAとBを入れ替えて記録しても（zの符号も反転）、指標は変わらない。
  auto swapped = fourPlayers();
  for (auto& match : swapped) {
    std::swap(match.playerA, match.playerB);
    match.condition = -match.condition;
  }
  // 全試合の先後を反転しても、回数差の絶対値は変わらない。
  auto reversed = fourPlayers();
  for (auto& match : reversed) match.condition = -match.condition;
  for (const auto& variant : {diagnoseMatching(swapped, 4, 1), diagnoseMatching(reversed, 4, 1)}) {
    expect(variant.size() == original.size(), "先後反転でも行数は同じ");
    for (std::size_t i = 0; i < variant.size() && i < original.size(); ++i) {
      expectRow(variant[i], original[i], "先後反転で指標が変わらない");
    }
  }
  // 同じ2人が先後を入れ替えて2回対戦すると、回数差は0に戻る。
  const auto pair = diagnoseMatching(history({{0, 1, 1}, {0, 1, -1}}), 2, 1);
  expect(pair.size() == 2 && pair[0].meanAbsSideImbalance == 1.0 &&
    pair[1].meanAbsSideImbalance == 0.0, "先後を入れ替えた再戦で回数差が0に戻る");
}

void rejectsInvalidHistories() {
  const auto valid = fourPlayers();
  expectRejected([&] { diagnoseMatching(valid, 3, 1); }, "奇数の人数を拒否");
  expectRejected([&] { diagnoseMatching(valid, 4, 0); }, "評価間隔0を拒否");
  expectRejected([&] { diagnoseMatching(valid, 4, 4); }, "総ラウンド数を超える評価間隔を拒否");
  expectRejected([&] { diagnoseMatching({}, 4, 1); }, "空の履歴を拒否");
  expectRejected([&] { diagnoseMatching({valid.begin(), valid.end() - 1}, 4, 1); },
    "途中で終わるラウンドを拒否");

  const auto rejectsChange = [&](const std::function<void(std::vector<Match>&)>& change,
                                 const std::string& message) {
    auto matches = valid;
    change(matches);
    expectRejected([&] { diagnoseMatching(matches, 4, 1); }, message);
  };
  rejectsChange([](auto& m) { m[2].matchID = 5; }, "試合IDの欠番を拒否");
  rejectsChange([](auto& m) { m[1].playerB = 4; }, "人数以上のIDを拒否");
  rejectsChange([](auto& m) { m[1].playerA = -1; }, "負のIDを拒否");
  rejectsChange([](auto& m) { m[1].playerB = m[1].playerA; }, "自己対戦を拒否");
  rejectsChange([](auto& m) { m[1] = {1, 0, 0, 2, 1, 1}; }, "同じラウンドでの2回目の対戦を拒否");
  rejectsChange([](auto& m) { m[3].condition = 0; }, "z=0を拒否");
}

}  // namespace

int main() {
  handCalculatedFourPlayers();
  knownRematchesAndInterval();
  sideReversal();
  rejectsInvalidHistories();
  if (failures != 0) {
    std::cerr << failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "matching diagnostics tests passed\n";
  return 0;
}
