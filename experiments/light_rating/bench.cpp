// 推定そのものの計算時間を測る（予測CSVの書き出しと評価は含まない）。
// 使い方：bench runディレクトリ 繰り返し回数
// 各評価時点（各人10試合ごと）までの試合を順に与え、次の4つを計測する。
//   Glicko：初期RD 250・rd_growth 5、期間10試合ごとの更新（project10_glickoと同じ関数）
//   WholeHistory：各評価時点で収束するまで推定し直す（refit、現行）
//   WholeHistory3：各評価時点で前の時点の解から3回だけ更新する（refitWithSweeps(3)）
//   WholeHistory3W10：WholeHistory3で、直近10評価時点の試合だけを保持する（固定ラグ）
// 出力：runディレクトリ名,手法,全時点の合計秒,最後の評価時点1回分の秒,最後の時点のレートの合計
// 秒は繰り返しの中央値（steady_clock）。レートの合計は、計算を省かれないための確認値。
#include "project10/io/config.hpp"
#include "project10/io/csv.hpp"
#include "project10/ratings/glicko.hpp"
#include "project10/ratings/whole_history.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace pr = project10::ratings;
using Clock = std::chrono::steady_clock;

namespace {

struct Timing {
  double total;  // 全時点の合計（秒）
  double last;   // 最後の評価時点1回分（秒）
  double check;  // 最後の時点のレートの合計
};

double seconds(Clock::time_point from, Clock::time_point to) {
  return std::chrono::duration<double>(to - from).count();
}

double median(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  return values[values.size() / 2];
}

// 計測対象を繰り返し実行し、中央値を返す。runは1回分のTimingを返す。
Timing measure(int repeats, const std::function<Timing()>& run) {
  std::vector<double> totals;
  std::vector<double> lasts;
  double check = 0.0;
  for (int r = 0; r < repeats; r++) {
    const Timing timing = run();
    totals.push_back(timing.total);
    lasts.push_back(timing.last);
    check = timing.check;
  }
  return {median(totals), median(lasts), check};
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 3) throw std::invalid_argument("usage: bench RUN_DIR REPEATS");
    const fs::path dir = argv[1];
    const int repeats = std::stoi(argv[2]);
    if (repeats < 1) throw std::invalid_argument("REPEATS must be positive");
    const auto config = project10::io::loadSimulationConfigFile(dir / "config.json");
    const int n = config.numPlayers;
    constexpr int interval = 10;
    if (config.ratingPeriodMatchesPerPlayer != interval) throw std::invalid_argument("period must be 10");
    const auto matches = project10::io::readMatchesCsv((dir / "matches.csv").string(), n, config.matchesPerPlayer,
                                                       config.ratingPeriodMatchesPerPlayer);
    const std::size_t perCheckpoint = static_cast<std::size_t>(interval) * n / 2;
    std::vector<std::vector<Match>> chunks;
    for (std::size_t begin = 0; begin < matches.size(); begin += perCheckpoint) {
      chunks.emplace_back(matches.begin() + begin, matches.begin() + begin + perCheckpoint);
    }

    const auto glicko = measure(repeats, [&] {
      const auto start = Clock::now();
      auto lastStart = start;
      auto states = initializeGlickoStates(n, 1500.0, 250.0);
      for (const auto& chunk : chunks) {
        lastStart = Clock::now();
        states = updateGlickoPeriod(states, chunk, 250.0, 5.0);
      }
      const auto end = Clock::now();
      double sum = 0.0;
      for (const auto& state : states) sum += state.rating;
      return Timing{seconds(start, end), seconds(lastStart, end), sum};
    });
    // sweeps：std::nulloptなら収束まで。kept：std::nulloptなら全試合を保持。
    const auto wholeHistory = [&](std::optional<int> sweeps, std::optional<int> kept) {
      return measure(repeats, [&] {
        const auto start = Clock::now();
        auto lastStart = start;
        pr::WholeHistoryEstimator estimator(n, 210.0, kept);
        const std::vector<pr::WholeHistoryEstimate>* estimates = nullptr;
        for (const auto& chunk : chunks) {
          lastStart = Clock::now();
          estimator.addMatches(chunk);
          estimates = sweeps ? &estimator.refitWithSweeps(*sweeps) : &estimator.refit();
        }
        const auto end = Clock::now();
        double sum = 0.0;
        for (const auto& estimate : *estimates) sum += estimate.rating;
        return Timing{seconds(start, end), seconds(lastStart, end), sum};
      });
    };
    const std::string name = dir.filename().string();
    const auto print = [&name](const char* method, const Timing& timing) {
      std::printf("%s,%s,%.6f,%.6f,%.6f\n", name.c_str(), method, timing.total, timing.last, timing.check);
    };
    print("Glicko", glicko);
    print("WholeHistory", wholeHistory(std::nullopt, std::nullopt));
    print("WholeHistory3", wholeHistory(3, std::nullopt));
    print("WholeHistory3W10", wholeHistory(3, 10));
  } catch (const std::exception& error) {
    std::fprintf(stderr, "error: %s\n", error.what());
    return 1;
  }
  return 0;
}
