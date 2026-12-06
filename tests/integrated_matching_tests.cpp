#include "project10/simulation/integrated_matching.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using project10::Player;
using project10::simulation::PairHistory;
using project10::simulation::MatchingContext;
using project10::ratings::SideMode;
using project10::simulation::Pairing;
using project10::simulation::selectHybridPairs;

const MatchingContext kHidden{1.0, SideMode::Hidden, 0.0, 0.0};

void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename F>
void expectsInvalid(F&& f, const std::string& message) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

std::vector<Player> makePlayers(int count) {
    std::vector<Player> result;
    for (int id = 0; id < count; ++id) {
        result.push_back({id, static_cast<double>(id), 1.0});
    }
    return result;
}

// 全員1回ずつ、自己対戦なし、ペアのID昇順、集合への登録を確認する。
void checkRound(const Pairing& pairs, int count, const PairHistory& history) {
    check(pairs.size() == static_cast<std::size_t>(count / 2), "ペア数が不正");
    std::vector<int> appearances(count, 0);
    for (auto [a, b] : pairs) {
        check(0 <= a && a < b && b < count, "IDの正規化が不正");
        ++appearances[a];
        ++appearances[b];
        check(history.count({a, b}) == 1, "履歴にペアが存在しない");
    }
    check(std::all_of(appearances.begin(), appearances.end(),
        [](int x) { return x == 1; }), "同一ラウンドの出場数が不正");
}

void testSkillMatchAndRematches() {
    const auto players = makePlayers(4);
    PairHistory history;
    std::mt19937_64 rng(123);

    auto first = selectHybridPairs(players, 0.0, rng, history, kHidden);
    checkRound(first, 4, history);
    check(first == Pairing({{0, 1}, {2, 3}}), "初回の隣接スキルマッチが不正");
    const auto historyBefore = history;

    auto second = selectHybridPairs(players, 0.0, rng, history, kHidden);
    checkRound(second, 4, history);
    for (const auto& pair : second) {
        check(historyBefore.count(pair) == 0, "スキルマッチで再戦が解消されていない");
    }
    check(history.size() == 4, "スキルマッチの履歴登録が不正");
}

void testFullRandomAndRecord() {
    const auto players = makePlayers(10);
    PairHistory empty, alreadyPlayed;
    // 全ての候補ペアが履歴にあっても、完全ランダムの結果は変わらない。
    for (int i = 0; i < 10; ++i) {
        for (int j = i + 1; j < 10; ++j) {
            alreadyPlayed.insert({i, j});
        }
    }
    std::mt19937_64 rngA(555), rngB(555);
    auto a = selectHybridPairs(players, 1.0, rngA, empty, kHidden);
    auto b = selectHybridPairs(players, 1.0, rngB, alreadyPlayed, kHidden);
    check(a == b, "完全ランダムが履歴の影響を受けている");
    checkRound(a, 10, empty);
    checkRound(b, 10, alreadyPlayed);
    check(empty.size() == 5, "探索マッチが履歴に追加されていない");
}

void testHistoryResetAndTenRounds() {
    const auto players = makePlayers(100);
    std::mt19937_64 rng(987654321);
    PairHistory history;
    // レーティングとは独立に、呼び出し側が履歴を初期化・リセットする。
    for (int round = 0; round < 20; ++round) {
        if (round % 10 == 0) history.clear();
        const auto previous = history;
        const auto pairs = selectHybridPairs(players, 0.0, rng, history, kHidden);
        checkRound(pairs, 100, history);
        for (const auto& pair : pairs) {
            check(previous.count(pair) == 0, "100人・10ラウンドで再戦が発生");
        }
    }
}

void testInputValidation() {
    auto players = makePlayers(4);
    PairHistory history;
    std::mt19937_64 rng(123);
    expectsInvalid([&] { selectHybridPairs(players, -0.01, rng, history, kHidden); }, "負の確率を受理");
    expectsInvalid([&] { selectHybridPairs(players, 1.01, rng, history, kHidden); }, "1超の確率を受理");
    expectsInvalid([&] {
        selectHybridPairs(players, std::numeric_limits<double>::quiet_NaN(), rng, history, kHidden);
    }, "NaN確率を受理");
    players.pop_back();
    expectsInvalid([&] { selectHybridPairs(players, 0.1, rng, history, kHidden); }, "奇数人数を受理");
    players = makePlayers(4);
    players[2].id = players[1].id;
    expectsInvalid([&] { selectHybridPairs(players, 0.1, rng, history, kHidden); }, "ID重複を受理");
    players = makePlayers(4);
    players[2].mean = std::numeric_limits<double>::infinity();
    expectsInvalid([&] { selectHybridPairs(players, 0.1, rng, history, kHidden); }, "無限大レートを受理");
    check(history.empty(), "入力エラー時に履歴が変更された");
}

void testReproducibilityAndNoMutation() {
    const auto players = makePlayers(20);
    const auto before = players;
    PairHistory history1, history2;
    std::mt19937_64 rng1(123456), rng2(123456);
    for (int round = 0; round < 5; ++round) {
        auto a = selectHybridPairs(players, 0.3, rng1, history1, kHidden);
        auto b = selectHybridPairs(players, 0.3, rng2, history2, kHidden);
        check(a == b && history1 == history2, "同一シードで結果が不一致");
    }
    for (std::size_t i = 0; i < players.size(); ++i) {
        check(players[i].id == before[i].id &&
              players[i].mean == before[i].mean &&
              players[i].variance == before[i].variance,
              "入力プレイヤーが変更された");
    }
}

// レート差が小さいだけの組合せではなく、分散を考慮して相手を選ぶ。
void testVarianceAwareSelection() {
    const std::vector<Player> players{
        {0, 0.00, 0.1}, {1, 0.01, 0.1},
        {2, 0.02, 5.0}, {3, 10.0, 0.1}
    };
    PairHistory history;
    std::mt19937_64 rng(100);
    const auto pairs = selectHybridPairs(players, 0.0, rng, history, kHidden);
    checkRound(pairs, 4, history);
    check(history.count({0, 2}) == 1,
          "分散の大きい近傍選手よりも隣接レートだけが優先された");
}

// 探索は履歴に関係なく完全ランダム、ただし結果はすべて履歴に残す。
// また、先手モードなどの評価条件が不正なら、履歴は変化しない。
void testContextAndNumericalValidation() {
    const auto players = makePlayers(8);
    PairHistory history;
    std::mt19937_64 rng(25);
    // 各モードで通常のマッチングが成立すること。
    for (const auto& ctx : {
            kHidden,
            MatchingContext{1.0, SideMode::Fixed, 0.15, 0.0},
            MatchingContext{1.0, SideMode::Adaptive, 0.15, 0.5}}) {
        PairHistory h;
        const auto pairs = selectHybridPairs(players, 0.0, rng, h, ctx);
        checkRound(pairs, 8, h);
    }
    expectsInvalid([&] {
        selectHybridPairs(players, 0.0, rng, history,
            MatchingContext{-1.0, SideMode::Hidden, 0.0, 0.0});
    }, "傾きの不正値を受理");
    expectsInvalid([&] {
        selectHybridPairs(players, 0.0, rng, history,
            MatchingContext{1.0, SideMode::Adaptive, 0.0, -1.0});
    }, "負の分散を受理");
    expectsInvalid([&] {
        selectHybridPairs(players, 0.0, rng, history,
            MatchingContext{1.0, SideMode::Fisher, 0.0, 0.1});
    }, "未実装のFisherを受理");
    check(history.empty(), "コンテキスト不正時に履歴を変更");

    // 先手効果が極端でも、数値的に安全に評価する。
    auto distant = makePlayers(4);
    distant[3].mean = 60.0;
    PairHistory h;
    const auto distantPairs = selectHybridPairs(
        distant, 0.0, rng, h, MatchingContext{1.0, SideMode::Adaptive, 0.4, 0.5});
    checkRound(distantPairs, 4, h);
}


// 実験想定規模で試合数・再戦数・履歴登録を検証する。
void testThousandPlayersTenRounds() {
    auto players = makePlayers(1000);
    for (Player& p : players) {
        // 統合レートと分散を簡単に模擬する。
        p.mean = 0.02 * p.id;
        p.variance = 0.05 + static_cast<double>((p.id * 17) % 101) / 25.0;
    }
    PairHistory history;
    std::mt19937_64 rng(42);
    const MatchingContext adaptive{1.0, SideMode::Adaptive, 0.25, 0.5};
    for (int round = 0; round < 10; ++round) {
        const auto previous = history;
        const auto pairs = selectHybridPairs(players, 0.0, rng, history, adaptive);
        checkRound(pairs, 1000, history);
        for (const auto& pair : pairs) {
            check(previous.count(pair) == 0,
                  "1000人・10ラウンドのスキルマッチで再戦が発生");
        }
    }
    check(history.size() == 5000, "1000人・10ラウンドの履歴数が不正");
}

} // 匿名名前空間

int main() {
    try {
        testSkillMatchAndRematches();
        testVarianceAwareSelection();
        testContextAndNumericalValidation();
        testThousandPlayersTenRounds();
        testFullRandomAndRecord();
        testHistoryResetAndTenRounds();
        testInputValidation();
        testReproducibilityAndNoMutation();
        std::cout << "integrated_matching_tests: 全テスト成功\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "integrated_matching_tests: 失敗: " << e.what() << '\n';
        return 1;
    }
}
