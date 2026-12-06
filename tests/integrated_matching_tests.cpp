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
using project10::simulation::Pairing;
using project10::simulation::selectHybridPairs;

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

    auto first = selectHybridPairs(players, 0.0, rng, history);
    checkRound(first, 4, history);
    check(first == Pairing({{0, 1}, {2, 3}}), "初回の隣接スキルマッチが不正");
    const auto historyBefore = history;

    auto second = selectHybridPairs(players, 0.0, rng, history);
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
    auto a = selectHybridPairs(players, 1.0, rngA, empty);
    auto b = selectHybridPairs(players, 1.0, rngB, alreadyPlayed);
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
        const auto pairs = selectHybridPairs(players, 0.0, rng, history);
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
    expectsInvalid([&] { selectHybridPairs(players, -0.01, rng, history); }, "負の確率を受理");
    expectsInvalid([&] { selectHybridPairs(players, 1.01, rng, history); }, "1超の確率を受理");
    expectsInvalid([&] {
        selectHybridPairs(players, std::numeric_limits<double>::quiet_NaN(), rng, history);
    }, "NaN確率を受理");
    players.pop_back();
    expectsInvalid([&] { selectHybridPairs(players, 0.1, rng, history); }, "奇数人数を受理");
    players = makePlayers(4);
    players[2].id = players[1].id;
    expectsInvalid([&] { selectHybridPairs(players, 0.1, rng, history); }, "ID重複を受理");
    players = makePlayers(4);
    players[2].mean = std::numeric_limits<double>::infinity();
    expectsInvalid([&] { selectHybridPairs(players, 0.1, rng, history); }, "無限大レートを受理");
    check(history.empty(), "入力エラー時に履歴が変更された");
}

void testReproducibilityAndNoMutation() {
    const auto players = makePlayers(20);
    const auto before = players;
    PairHistory history1, history2;
    std::mt19937_64 rng1(123456), rng2(123456);
    for (int round = 0; round < 5; ++round) {
        auto a = selectHybridPairs(players, 0.3, rng1, history1);
        auto b = selectHybridPairs(players, 0.3, rng2, history2);
        check(a == b && history1 == history2, "同一シードで結果が不一致");
    }
    for (std::size_t i = 0; i < players.size(); ++i) {
        check(players[i].id == before[i].id &&
              players[i].mean == before[i].mean &&
              players[i].variance == before[i].variance,
              "入力プレイヤーが変更された");
    }
}
} // 匿名名前空間

int main() {
    try {
        testSkillMatchAndRematches();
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
