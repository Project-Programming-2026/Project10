#include "project10/evaluation/integrated_online.hpp"
#include "project10/evaluation/ranking.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace project10::evaluation;

void write(const fs::path& path, const std::string& text) {
  std::ofstream file(path);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file << text;
  file.close();
}
void near(double value, double expected) {
  if (!(std::abs(value - expected) < 1e-12)) throw std::runtime_error("unexpected metric");
}
template <typename Function>
void rejects(Function operation) {
  try { operation(); } catch (const std::exception&) { return; }
  throw std::runtime_error("malformed evaluation input was accepted");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) return 1;
  try {
    const fs::path dir = argv[1];
    fs::create_directories(dir);
    const auto online = (dir / "online.csv").string();
    const std::vector<Match> matches{{10, 0, 0, 1, 0, 1}, {30, 0, 1, 0, 1, -1}};
    const std::string header = "run_id,match_id,player_a,player_b,z,p_a,log_p_a,log_p_b\n";
    const std::string first = "1,10,0,1,1,1,0,-800\n";
    const std::string last = "1,30,1,0,-1,0.5,-0.6931471805599453,-0.6931471805599453\n";
    write(online, header + last + first);
    const auto result = evaluateIntegratedOnline(online, 1, matches, false);
    near(result.logLoss, (800 + std::log(2.0)) / 2);
    near(result.brier, 0.625);
    write(online, header + first);
    rejects([&] { evaluateIntegratedOnline(online, 1, matches, false); });
    write(online, header + first + first);
    rejects([&] { evaluateIntegratedOnline(online, 1, matches, false); });
    write(online, header + "1,10,1,0,1,1,0,-800\n" + last);
    rejects([&] { evaluateIntegratedOnline(online, 1, matches, false); });

    const auto positive = (dir / "plus.csv").string(), negative = (dir / "minus.csv").string();
    const auto predictions = (dir / "predictions.csv").string();
    write(positive, "player_a,player_b,p_a_wins\n0,1,0.75\n");
    write(negative, "player_a,player_b,p_a_wins\n0,1,0.25\n");
    const std::string pairHeader = "run_id,matches_per_player,player_a,player_b,";
    for (const auto& forecast : {pairHeader + "predicted_p_a_wins\n1,1,0,1,0.5\n",
                                  pairHeader + "z,predicted_p_a_wins\n1,1,0,1,-1,0.25\n1,1,0,1,1,0.75\n"}) {
      write(predictions, forecast);
      const auto evaluated = evaluateIntegratedPairs(predictions, positive, negative, 1, 2, 1, 1);
      near(evaluated.marginalMse.at(0).mse, 0.0);
      near(evaluated.hiddenMseFloor, 0.0625);
    }
    write(predictions, pairHeader + "z,predicted_p_a_wins\n1,1,0,1,-1,0.25\n");
    rejects([&] { evaluateIntegratedPairs(predictions, positive, negative, 1, 2, 1, 1); });
    rejects([] { RankingEvaluator(1, 1, 1, {0.0, 0.0}); });

    const auto paired = summarizePairedMetrics({{3, 0.25}, {1, 0.5}}, {{1, 0.25}, {3, 0.75}});
    near(paired.differences.at(0).value, 0.25);
    near(paired.differences.at(1).value, -0.5);
    near(paired.mean, -0.125);
    near(paired.sampleStddev.value(), std::sqrt(0.28125));
    if (paired.improvements != 1) throw std::runtime_error("wrong number of improved seeds");
    if (summarizePairedMetrics({{1, 0.25}}, {{1, 0.0}}).sampleStddev) return 1;
    rejects([] { summarizePairedMetrics({{1, 0.25}}, {{3, 0.25}}); });
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
