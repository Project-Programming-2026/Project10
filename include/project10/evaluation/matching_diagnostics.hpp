#pragma once

#include "project10/simulation/matches.hpp"

#include <vector>

namespace project10::evaluation {

// 1行は「roundラウンド目までの全試合」を累積した対戦グラフの指標。
// 1ラウンドは全員が1試合ずつ行うnumPlayers/2試合で、match_idの順に並ぶ。
struct MatchingDiagnostics {
  int round;                    // 1人当たりの累積試合数
  int components;               // 連結成分数。まだ誰とも対戦していない選手は1人で1成分
  int maxComponent;             // 最大連結成分の人数
  double meanUniqueOpponents;   // 異なる対戦相手の人数の全選手平均
  double repeatRate;            // 既出ペアの試合数 / 累積試合数
  double meanAbsSideImbalance;  // |先手回数 − 後手回数| の全選手平均
};

// interval, 2*interval, ... ラウンド目の指標を返す。総ラウンド数が
// intervalの倍数でなければ、最後の倍数より後のラウンドは行に含めない。
// 試合IDの欠番、範囲外のID、自己対戦、同じラウンドでの2回目の対戦、
// zが±1以外、端数のラウンドはstd::invalid_argumentにする。
std::vector<MatchingDiagnostics> diagnoseMatching(
  const std::vector<Match>& matches, int numPlayers, int interval);

}  // namespace project10::evaluation
