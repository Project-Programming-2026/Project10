#include "project10/io/csv.hpp"
#include "project10/ratings/integrated_prior.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace project10::ratings;

namespace {
void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
void near(double actual, double expected) {
  require(std::abs(actual - expected) < 1e-12, "数値が許容誤差内で一致しません");
}
template <class F> void rejects(F action) {
  bool failed = false;
  try { action(); } catch (const std::invalid_argument&) { failed = true; } catch (const std::runtime_error&) { failed = true; }
  require(failed, "不正な入力が受け付けられました");
}

void initialVariance() {
  // T = ((1 + 0.5) + (1 + 0.5) + (4 + 1)) / 3 = 8/3
  const std::vector<Marginal> sample{{1.0, 0.5}, {-1.0, 0.5}, {2.0, 1.0}};
  near(referenceSecondMoment(sample), 8.0 / 3.0);
  require(estimateInitialVariance(sample, 0.0) == 2.0, "alpha=0で標準の初期分散2になりません");
  near(estimateInitialVariance(sample, 0.25), 0.75 * 2.0 + 0.25 * 8.0 / 3.0);
  near(estimateInitialVariance(sample, 0.5), 0.5 * 2.0 + 0.5 * 8.0 / 3.0);

  // T = 9 + 1.4 = 10.4。alpha=0.25で4.1になり、上限4に収める。alpha=0は分布によらず2。
  const std::vector<Marginal> wide{{3.0, 1.4}};
  require(estimateInitialVariance(wide, 0.25) == 4.0, "上限4に制限されません");
  require(estimateInitialVariance(wide, 0.5) == 4.0, "上限4に制限されません");
  require(estimateInitialVariance(wide, 0.0) == 2.0, "alpha=0で学習分布を使っています");
  // alphaが0.5以下ではV0 >= 1なので、下限は T=0, alpha=0.5 の境界でだけ届く。
  const std::vector<Marginal> narrow{{0.0, 0.0}, {0.0, 0.0}};
  require(estimateInitialVariance(narrow, 0.5) == 1.0, "下限の境界で1になりません");

  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  rejects([] { estimateInitialVariance({}, 0.25); });
  rejects([] { referenceSecondMoment({}); });
  rejects([&] { estimateInitialVariance({{nan, 1.0}}, 0.25); });
  rejects([&] { estimateInitialVariance({{0.0, inf}}, 0.25); });
  rejects([] { estimateInitialVariance({{0.0, -0.1}}, 0.0); });
  rejects([&] { referenceSecondMoment({{1.0, -0.1}}); });
  rejects([&] { estimateInitialVariance(sample, 0.3); });
  rejects([&] { estimateInitialVariance(sample, nan); });
}

void alphaSelection() {
  require(chooseAlpha({{0.5, 0.71}, {0.0, 0.70}, {0.25, 0.69}}) == 0.25, "Log Lossが最小のalphaを選びません");
  require(chooseAlpha({{0.25, 0.69}, {0.5, 0.70}, {0.0, 0.69}}) == 0.0, "同値で小さいalphaを選びません");
  require(chooseAlpha({{0.5, 0.6}, {0.25, 0.6}, {0.0, 0.7}}) == 0.25, "同値で小さいalphaを選びません");
  require(chooseAlpha({{0.0, 0.0}, {0.25, 0.1}, {0.5, 0.2}}) == 0.0, "Log Loss 0を受け付けません");

  const double nan = std::numeric_limits<double>::quiet_NaN();
  rejects([] { chooseAlpha({{0.0, 0.7}, {0.25, 0.6}}); });
  rejects([] { chooseAlpha({{0.0, 0.7}, {0.25, 0.6}, {0.25, 0.5}}); });
  rejects([] { chooseAlpha({{0.0, 0.7}, {0.25, 0.6}, {0.5, 0.5}, {0.5, 0.4}}); });
  rejects([] { chooseAlpha({{0.0, 0.7}, {0.25, 0.6}, {0.3, 0.5}}); });
  rejects([&] { chooseAlpha({{0.0, 0.7}, {0.25, nan}, {0.5, 0.5}}); });
  rejects([] { chooseAlpha({{0.0, 0.7}, {0.25, -0.1}, {0.5, 0.5}}); });
}

void marginalsCsv(const fs::path& dir) {
  const std::string header = "run_id,matches_per_player,player_id,mean,variance\n";
  const auto write = [&](const std::string& name, const std::string& body) {
    std::ofstream(dir / name) << header << body;
    return (dir / name).string();
  };
  const auto valid = write("valid.csv", "7,10,1,-0.5,1.5\n7,10,0,0.5,1.25\n7,20,0,0.75,1\n7,20,1,-0.75,1\n");
  const auto marginals = project10::io::readPlayerMarginalsCsv(valid, 7, 10);
  require(marginals.size() == 2 && marginals[0].mean == 0.5 && marginals[0].variance == 1.25 &&
          marginals[1].mean == -0.5 && marginals[1].variance == 1.5, "指定した時点の値をID順に読み込みません");

  rejects([&] { project10::io::readPlayerMarginalsCsv(valid, 8, 10); });
  rejects([&] { project10::io::readPlayerMarginalsCsv(valid, 7, 15); });
  const auto duplicate = write("duplicate.csv", "7,10,0,0,1\n7,10,1,0,1\n7,10,1,0,1\n");
  rejects([&] { project10::io::readPlayerMarginalsCsv(duplicate, 7, 10); });
  const auto gap = write("gap.csv", "7,10,0,0,1\n7,10,2,0,1\n");
  rejects([&] { project10::io::readPlayerMarginalsCsv(gap, 7, 10); });
  const auto zeroVariance = write("zero.csv", "7,10,0,0,1\n7,10,1,0,0\n");
  rejects([&] { project10::io::readPlayerMarginalsCsv(zeroVariance, 7, 10); });
  // 使わない時点の行も、形式と値は検査する。
  const auto otherCheckpoint = write("other.csv", "7,10,0,0,1\n7,10,1,0,1\n7,20,0,nan,1\n");
  rejects([&] { project10::io::readPlayerMarginalsCsv(otherCheckpoint, 7, 10); });
  std::ofstream(dir / "histogram.csv") << "bin_lower,bin_upper,count\n-1,0,3\n0,1,4\n";
  rejects([&] { project10::io::readPlayerMarginalsCsv((dir / "histogram.csv").string(), 7, 10); });
}
}  // namespace

int main() {
  try {
    const auto dir = fs::path("test-work") / "integrated-prior-unit";
    fs::remove_all(dir);
    fs::create_directories(dir);
    initialVariance();
    alphaSelection();
    marginalsCsv(dir);
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
