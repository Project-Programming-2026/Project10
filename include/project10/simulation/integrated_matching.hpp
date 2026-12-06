#pragma once

#include "project10/player.hpp"

#include <random>
#include <set>
#include <utility>
#include <vector>

namespace project10::simulation {

// 1ラウンド分の対戦ペア。各ペアにはプレイヤーIDを昇順で格納する。
using Pairing = std::vector<std::pair<int, int>>;

// 履歴には (小さいID, 大きいID) の形で対戦済みペアを保存する。
using PairHistory = std::set<std::pair<int, int>>;

// 1ラウンド分の対戦ペアを生成し、確定した全ペアを history に登録する。
// ・explorationProbability の確率で完全ランダムマッチを行う。
//   ランダムマッチでは再戦回避をせず、対戦結果のペアのみ履歴に追加する。
// ・それ以外では mean が近い者同士を組み、再戦ペアがあれば
//   2組間の相手交換によって再戦を可能な範囲で解消する。
//   交換候補は「両方とも未対戦」を条件とし、レート差の増加が最小のものを選ぶ。
// ・各プレイヤーは1ラウンドに1回だけ登場する。
// ・戻り値と history のペアはともにID昇順で正規化する。
// ・ペア内の順序は先手・後手を意味しない。先手・後手は別処理で決める。
// ・history の初期化と規定ラウンド数ごとの clear() は呼び出し側で行う。
// ・プレイヤー数が奇数、IDが負または重複、mean が非有限値、
//   探索確率が[0,1]外の場合は std::invalid_argument を送出する。
// ※再戦回避は可能な範囲で行うため、少人数などでは再戦が残ることがある。
Pairing selectHybridPairs(
    const std::vector<Player>& players,
    double explorationProbability,
    std::mt19937_64& matchingRng,
    PairHistory& history
);

} // namespace project10::simulation
