#include "project10/simulation/integrated_matching.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace project10::simulation {
namespace {

using Pair = std::pair<int, int>;
constexpr std::size_t kCandidateCount = 16;
constexpr double kInvSqrt2 = 0.70710678118654752440;
constexpr double kInvSqrt2Pi = 0.39894228040143267794;

Pair normalizePair(int a, int b) {
    if (a > b) std::swap(a, b);
    return {a, b};
}

// 指定された先後条件における、2人の分散減少量の期待値。
// U = (vi^2 + vj^2) / c^2 * phi(t)^2 / (Phi(t) Phi(-t))。
// 先手効果の分散減少量は、この式の評価対象に含めない。
double expectedVarianceReduction(
    const Player& a,
    const Player& b,
    double sideSign,
    const MatchingContext& context
) {
    const double sideVariance =
        context.sideMode == ratings::SideMode::Adaptive ? context.sideVariance : 0.0;
    const double sideMean =
        context.sideMode == ratings::SideMode::Hidden ? 0.0 : context.sideMean;

    const double inverseSlope = 1.0 / context.slope;
    const double c = std::sqrt(inverseSlope * inverseSlope +
                               a.variance + b.variance + sideSign * sideSign * sideVariance);
    if (!(c > 0.0) || !std::isfinite(c)) {
        throw std::domain_error("期待分散減少量の分母が不正です");
    }

    const double u = a.mean - b.mean + sideSign * sideMean;
    const double t = u / c;
    if (!std::isfinite(t)) {
        throw std::domain_error("期待分散減少量の標準化差が不正です");
    }

    // |t| を使って小さい側の確率を erfc で計算し、1-Phi(t) の桁落ちを避ける。
    const double tail = 0.5 * std::erfc(std::abs(t) * kInvSqrt2);
    const double density = kInvSqrt2Pi * std::exp(-0.5 * t * t);
    if (tail == 0.0 || density == 0.0) return 0.0;

    // density^2 を先に作ると t が大きいときに早期アンダーフローするため、
    // density / tail を先に計算する。
    const double likelihood = density * (density / tail) / (1.0 - tail);
    const double va = a.variance / c;
    const double vb = b.variance / c;
    const double score = (va * va + vb * vb) * likelihood;
    if (!std::isfinite(score) || score < 0.0) {
        throw std::domain_error("期待分散減少量の計算が不正です");
    }
    return score;
}

// 先後は後で等確率で決定するので、その期待値を対戦カードのスコアとする。
double pairUtility(const Player& a, const Player& b,
                   const MatchingContext& context) {
    if (context.sideMode == ratings::SideMode::Hidden) {
        return expectedVarianceReduction(a, b, 0.0, context);
    }
    return 0.5 * (expectedVarianceReduction(a, b, +1.0, context) +
                  expectedVarianceReduction(a, b, -1.0, context));
}

void validateInputs(const std::vector<Player>& players,
                    double probability, const MatchingContext& context) {
    if (!(probability >= 0.0 && probability <= 1.0)) {
        throw std::invalid_argument("explorationProbability は [0,1] で指定してください");
    }
    if (players.size() % 2 != 0) {
        throw std::invalid_argument("プレイヤー数は偶数である必要があります");
    }
    if (!(context.slope > 0.0) || !std::isfinite(context.slope) ||
        !std::isfinite(context.sideMean) ||
        !(context.sideVariance >= 0.0) || !std::isfinite(context.sideVariance)) {
        throw std::invalid_argument("MatchingContext の数値が不正です");
    }
    if (context.sideMode == ratings::SideMode::Fisher) {
        throw std::invalid_argument("Fisher モードのマッチングは未対応です");
    }
    if (context.sideMode != ratings::SideMode::Hidden &&
        context.sideMode != ratings::SideMode::Fixed &&
        context.sideMode != ratings::SideMode::Adaptive) {
        throw std::invalid_argument("不正な先手モードです");
    }
    if (context.sideMode == ratings::SideMode::Hidden &&
        (context.sideMean != 0.0 || context.sideVariance != 0.0)) {
        throw std::invalid_argument("Hidden モードでは先手平均と分散は0です");
    }
    if (context.sideMode == ratings::SideMode::Fixed && context.sideVariance != 0.0) {
        throw std::invalid_argument("Fixed モードでは先手分散は0です");
    }
    std::unordered_set<int> ids;
    ids.reserve(players.size());
    for (const Player& player : players) {
        if (player.id < 0 || !ids.insert(player.id).second ||
            !std::isfinite(player.mean) ||
            !(player.variance >= 0.0) || !std::isfinite(player.variance)) {
            throw std::invalid_argument("プレイヤーID・平均・分散が不正です");
        }
    }
}

// 期間内に対戦したペアを、別の2人との交換で解消する。
// 交換先の2ペアがどちらも未対戦であることを必須条件とする。
void avoidRematches(Pairing& pairs, const PairHistory& history,
                    const std::unordered_map<int, const Player*>& playerById,
                    const MatchingContext& context) {
    const auto utility = [&](const Pair& p) {
        return pairUtility(*playerById.at(p.first), *playerById.at(p.second), context);
    };
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        if (history.count(pairs[i]) == 0) continue;
        const auto [a, b] = pairs[i];
        bool found = false;
        std::size_t bestJ = 0;
        Pair bestFirst{}, bestSecond{};
        double bestUtility = -1.0;

        for (std::size_t j = 0; j < pairs.size(); ++j) {
            if (i == j) continue;
            const auto [c, d] = pairs[j];
            const Pair proposals[2][2] = {
                {normalizePair(a, c), normalizePair(b, d)},
                {normalizePair(a, d), normalizePair(b, c)}
            };
            for (const auto& proposal : proposals) {
                if (history.count(proposal[0]) != 0 ||
                    history.count(proposal[1]) != 0) continue;

                const double total = utility(proposal[0]) + utility(proposal[1]);
                if (!found || total > bestUtility) {
                    found = true;
                    bestJ = j;
                    bestFirst = proposal[0];
                    bestSecond = proposal[1];
                    bestUtility = total;
                }
            }
        }
        if (found) {
            pairs[i] = bestFirst;
            pairs[bestJ] = bestSecond;
        }
    }
}

} // 匿名名前空間

Pairing selectHybridPairs(
    const std::vector<Player>& players,
    double explorationProbability,
    std::mt19937_64& matchingRng,
    PairHistory& history,
    const MatchingContext& context
) {
    validateInputs(players, explorationProbability, context);
    const std::size_t n = players.size();
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::shuffle(order.begin(), order.end(), matchingRng);

    // モード選択はペアごとではなく、ラウンドに1回だけ行う。
    std::bernoulli_distribution explore(explorationProbability);
    const bool randomRound = explore(matchingRng);

    Pairing pairs;
    pairs.reserve(n / 2);

    if (randomRound) {
        // 完全ランダムでは履歴を参照せず、シャッフル順に組む。
        for (std::size_t i = 0; i < n; i += 2) {
            pairs.push_back(normalizePair(players[order[i]].id, players[order[i + 1]].id));
        }
    } else {
        // 同点のときはシャッフル後の順序を保ち、実力で安定ソートする。
        std::stable_sort(order.begin(), order.end(),
            [&](std::size_t a, std::size_t b) {
                return players[a].mean < players[b].mean;
            });

        std::vector<bool> used(n, false);
        for (std::size_t pos = 0; pos < n; ++pos) {
            if (used[pos]) continue;
            const Player& anchor = players[order[pos]];
            std::size_t bestPos = n;
            double bestScore = -1.0;

            // 未割当選手の中から実力差が小さい最大16人を候補とする。
            // anchorは未割当の最下位なので、後ろを順に探せば近い順になる。
            std::vector<std::size_t> candidates;
            candidates.reserve(kCandidateCount);
            for (std::size_t j = pos + 1; j < n && candidates.size() < kCandidateCount; ++j) {
                if (!used[j]) candidates.push_back(j);
            }

            // まず近傍16人の未対戦候補だけを比較する。
            for (const std::size_t j : candidates) {
                if (history.count(normalizePair(anchor.id, players[order[j]].id)) != 0) continue;
                const double u = pairUtility(anchor, players[order[j]], context);
                if (bestPos == n || u > bestScore) {
                    bestPos = j;
                    bestScore = u;
                }
            }

            // 16人全員が再戦なら、未割当の他の選手まで候補を拡張する。
            if (bestPos == n) {
                for (std::size_t j = pos + 1; j < n; ++j) {
                    if (used[j] || history.count(normalizePair(anchor.id, players[order[j]].id)) != 0) continue;
                    const double u = pairUtility(anchor, players[order[j]], context);
                    if (bestPos == n || u > bestScore) {
                        bestPos = j;
                        bestScore = u;
                    }
                }
            }

            // どうしても再戦しかない場合は、近傍からU最大の相手を選ぶ。
            if (bestPos == n) {
                for (const std::size_t j : candidates) {
                    const double u = pairUtility(anchor, players[order[j]], context);
                    if (bestPos == n || u > bestScore) {
                        bestPos = j;
                        bestScore = u;
                    }
                }
            }
            if (bestPos == n) throw std::logic_error("未割当の対戦相手が存在しません");

            used[pos] = true;
            used[bestPos] = true;
            pairs.push_back(normalizePair(anchor.id, players[order[bestPos]].id));
        }

        // 貪欲法で残った再戦があれば、ペアの交換で修正する。
        std::unordered_map<int, const Player*> playerById;
        playerById.reserve(n);
        for (const Player& player : players) playerById.emplace(player.id, &player);
        avoidRematches(pairs, history, playerById, context);
    }

    // 全件計算を終えるまで履歴を変更しない。
    for (const Pair& p : pairs) history.insert(p);
    return pairs;
}

} // namespace project10::simulation
