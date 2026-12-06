#include "project10/simulation/integrated_matching.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace project10::simulation {
namespace {

using Pair = std::pair<int, int>;

// 対戦順序を区別せず、IDの小さい方を先にする。
Pair normalizePair(int a, int b) {
    if (a > b) std::swap(a, b);
    return {a, b};
}

// スキルマッチで生じた再戦ペアについて、別ペアとの相手交換を試す。
// 交換後の2ペアがともに未対戦である場合だけ採用する。
void avoidRematches(
    Pairing& pairs,
    const PairHistory& history,
    const std::unordered_map<int, double>& meanById
) {
    const auto gap = [&](const Pair& pair) {
        return std::abs(meanById.at(pair.first) - meanById.at(pair.second));
    };

    for (std::size_t i = 0; i < pairs.size(); ++i) {
        if (history.count(pairs[i]) == 0) continue;

        const auto [a, b] = pairs[i];
        bool found = false;
        std::size_t bestJ = 0;
        Pair bestFirst, bestSecond;
        double bestCostIncrease = std::numeric_limits<double>::infinity();

        for (std::size_t j = 0; j < pairs.size(); ++j) {
            if (j == i) continue;

            const auto [c, d] = pairs[j];
            const double oldCost = gap(pairs[i]) + gap(pairs[j]);

            const Pair candidates[2][2] = {
                {normalizePair(a, c), normalizePair(b, d)},
                {normalizePair(a, d), normalizePair(b, c)}
            };

            for (const auto& candidate : candidates) {
                const Pair& first = candidate[0];
                const Pair& second = candidate[1];

                // 交換によって別の再戦を発生させない。
                if (history.count(first) != 0 || history.count(second) != 0) {
                    continue;
                }

                const double costIncrease =
                    gap(first) + gap(second) - oldCost;
                if (!found || costIncrease < bestCostIncrease) {
                    found = true;
                    bestJ = j;
                    bestFirst = first;
                    bestSecond = second;
                    bestCostIncrease = costIncrease;
                }
            }
        }

        if (found) {
            pairs[i] = bestFirst;
            pairs[bestJ] = bestSecond;
        }
        // 解消できない場合は再戦ペアを残し、処理を続ける。
    }
}

} // 匿名名前空間

Pairing selectHybridPairs(
    const std::vector<Player>& players,
    double explorationProbability,
    std::mt19937_64& matchingRng,
    PairHistory& history
) {
    if (!(explorationProbability >= 0.0 && explorationProbability <= 1.0)) {
        throw std::invalid_argument("explorationProbability must be in [0, 1]");
    }

    const std::size_t n = players.size();
    if (n % 2 != 0) {
        throw std::invalid_argument("player count must be even");
    }

    std::unordered_set<int> ids;
    ids.reserve(n);
    std::unordered_map<int, double> meanById;
    meanById.reserve(n);
    for (const Player& player : players) {
        if (player.id < 0 || !ids.insert(player.id).second) {
            throw std::invalid_argument("player IDs must be unique and nonnegative");
        }
        if (!std::isfinite(player.mean)) {
            throw std::invalid_argument("player mean must be finite");
        }
        meanById.emplace(player.id, player.mean);
    }

    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::shuffle(order.begin(), order.end(), matchingRng);

    // ランダムかスキルマッチかは、ラウンド単位で一度だけ抽選する。
    std::bernoulli_distribution explore(explorationProbability);
    const bool randomRound = explore(matchingRng);

    if (!randomRound) {
        // 同一レートのプレイヤーはシャッフル後の順序を維持する。
        std::stable_sort(order.begin(), order.end(),
            [&](std::size_t a, std::size_t b) {
                return players[a].mean < players[b].mean;
            });
    }

    Pairing pairs;
    pairs.reserve(n / 2);
    for (std::size_t i = 0; i < n; i += 2) {
        pairs.push_back(normalizePair(
            players[order[i]].id,
            players[order[i + 1]].id
        ));
    }

    if (!randomRound) {
        // スキルマッチの場合だけ履歴を参照して再戦を回避する。
        avoidRematches(pairs, history, meanById);
    }

    // ランダム／スキルマッチの区別なく、確定した全ペアを履歴に登録する。
    for (const Pair& pair : pairs) {
        history.insert(pair);
    }

    return pairs;
}

} // namespace project10::simulation
