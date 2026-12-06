#pragma once

#include "project10/player.hpp"
#include "project10/ratings/integrated.hpp"

#include <random>
#include <set>
#include <utility>
#include <vector>

namespace project10::simulation {

// 1ラウンド分の対戦ペア。各ペアは (小さいID, 大きいID) で格納する。
using Pairing = std::vector<std::pair<int, int>>;

// 再戦回避用の履歴。探索（完全ランダム）で成立した試合も記録する。
using PairHistory = std::set<std::pair<int, int>>;

// 期待分散減少量 U の計算に必要なレーティング状態。
// slope は正規化実力に対するプロビットの傾き。
// sideMean/sideVariance は統合レーティングが保持する現在の先手効果。
// Hidden では先手効果を使わず、Fixed では先手分散を0として扱う。
// Fisher は現段階では未対応。
struct MatchingContext {
    double slope;
    ratings::SideMode sideMode;
    double sideMean;
    double sideVariance;
};

// 1ラウンド分のペアを生成し、確定した全ペアを history に登録する。
// ・explorationProbability の確率で完全ランダムマッチを行う。
//   この場合は再戦を回避せず、確定ペアを履歴へ登録する。
// ・それ以外では、未割当の選手ごとに mean の近い最大16人を候補とし、
//   仕様書の期待分散減少量 U が最大の相手を選ぶ。
//   未対戦候補を優先し、見つからなければ候補範囲を拡張する。
// ・残った再戦は2組間の相手交換で可能な範囲で減らす。
//   交換後の2ペアが未対戦であることを条件とし、U の合計が最大の案を選ぶ。
// ・先後はこの関数では決めず、先後が等確率であるものとして
//   z=+1 と z=-1 の U を平均する。Hidden の場合は z=0 とする。
// ・戻り値と履歴の各ペアはID昇順。各選手はちょうど1回参加する。
// ・履歴の生成と、rating_period_matches_per_player ごとの消去は呼び出し側で行う。
// ・不正な入力（奇数人数、重複ID、非有限の値、確率や分散の範囲外など）は
//   std::invalid_argument を送出する。
Pairing selectHybridPairs(
    const std::vector<Player>& players,
    double explorationProbability,
    std::mt19937_64& matchingRng,
    PairHistory& history,
    const MatchingContext& context
);

} // namespace project10::simulation
