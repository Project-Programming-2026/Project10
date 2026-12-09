#include "project10/evaluation/matching_diagnostics.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <stdexcept>
#include <unordered_set>

namespace project10::evaluation {
namespace {

// 対戦グラフの連結成分を、試合を辺として1本ずつ加えながら数える。
class DisjointSets {
public:
  explicit DisjointSets(int count)
    : parent_(count), size_(count, 1), components_(count), largest_(1) {
    std::iota(parent_.begin(), parent_.end(), 0);
  }

  void unite(int first, int second) {
    first = root(first);
    second = root(second);
    if (first == second) return;
    if (size_[first] < size_[second]) std::swap(first, second);
    parent_[second] = first;
    size_[first] += size_[second];
    --components_;
    largest_ = std::max(largest_, size_[first]);
  }

  int components() const { return components_; }
  int largest() const { return largest_; }

private:
  int root(int player) {
    while (parent_[player] != player) {
      parent_[player] = parent_[parent_[player]];
      player = parent_[player];
    }
    return player;
  }

  std::vector<int> parent_;
  std::vector<int> size_;
  int components_;
  int largest_;
};

}  // namespace

std::vector<MatchingDiagnostics> diagnoseMatching(
  const std::vector<Match>& matches, int numPlayers, int interval) {
  if (numPlayers < 2 || numPlayers % 2 != 0) {
    throw std::invalid_argument("人数は2以上の偶数にしてください。");
  }
  if (interval <= 0) throw std::invalid_argument("評価間隔は正の整数にしてください。");
  const auto matchesPerRound = static_cast<std::size_t>(numPlayers / 2);
  if (matches.empty() || matches.size() % matchesPerRound != 0) {
    throw std::invalid_argument("対戦履歴が空か、途中で終わるラウンドがあります。");
  }
  const auto rounds = matches.size() / matchesPerRound;
  if (rounds < static_cast<std::size_t>(interval)) {
    throw std::invalid_argument("評価間隔が総ラウンド数を超えています。");
  }

  DisjointSets graph(numPlayers);
  std::unordered_set<std::uint64_t> playedPairs;
  std::vector<std::size_t> lastRound(numPlayers, rounds);
  // 先手なら+1、後手なら−1を足す。絶対値が先後の回数差になる。
  std::vector<long long> sideBalance(numPlayers, 0);
  std::size_t repeatedMatches = 0;
  std::vector<MatchingDiagnostics> rows;

  for (std::size_t index = 0; index < matches.size(); ++index) {
    const auto& match = matches[index];
    const auto round = index / matchesPerRound;
    if (match.matchID != index) throw std::invalid_argument("試合IDが0からの連番になっていません。");
    if (match.playerA < 0 || match.playerA >= numPlayers ||
        match.playerB < 0 || match.playerB >= numPlayers || match.playerA == match.playerB) {
      throw std::invalid_argument("範囲外のプレイヤーID、または自己対戦があります。");
    }
    if (lastRound[match.playerA] == round || lastRound[match.playerB] == round) {
      throw std::invalid_argument("同じラウンドで2回以上対戦している選手がいます。");
    }
    if (match.condition != 1 && match.condition != -1) {
      throw std::invalid_argument("先後zには1または-1を指定してください。");
    }
    lastRound[match.playerA] = round;
    lastRound[match.playerB] = round;

    graph.unite(match.playerA, match.playerB);
    const auto low = static_cast<std::uint64_t>(std::min(match.playerA, match.playerB));
    const auto high = static_cast<std::uint64_t>(std::max(match.playerA, match.playerB));
    if (!playedPairs.insert(low * static_cast<std::uint64_t>(numPlayers) + high).second) {
      ++repeatedMatches;
    }
    sideBalance[match.playerA] += match.condition;
    sideBalance[match.playerB] -= match.condition;

    const auto played = index + 1;
    const auto completedRounds = played / matchesPerRound;
    if (played % matchesPerRound != 0 || completedRounds % static_cast<std::size_t>(interval) != 0) {
      continue;
    }
    long long imbalance = 0;
    for (const auto balance : sideBalance) imbalance += std::llabs(balance);
    rows.push_back({static_cast<int>(completedRounds), graph.components(), graph.largest(),
      2.0 * static_cast<double>(playedPairs.size()) / numPlayers,
      static_cast<double>(repeatedMatches) / static_cast<double>(played),
      static_cast<double>(imbalance) / numPlayers});
  }
  return rows;
}

}  // namespace project10::evaluation
