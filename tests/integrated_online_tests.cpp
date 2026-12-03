#include "project10/evaluation/integrated_online.hpp"
#include "project10/evaluation/run.hpp"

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
void near(double value, double expected, double tolerance = 1e-12) {
  if (!(std::abs(value - expected) < tolerance)) throw std::runtime_error("unexpected metric");
}
template <typename Function>
void rejects(Function operation) {
  try { operation(); } catch (const std::exception&) { return; }
  throw std::runtime_error("malformed evaluation input was accepted");
}

void testOnline() {
  const std::string path = "online.csv", conditions = "conditions.csv";
  const std::vector<Match> matches{{1, 0, 1, 0, 1}, {0, 0, 0, 1, 0}};
  const std::string header = "run_id,match_id,player_a,player_b,z,p_a,log_p_a,log_p_b\n";
  const std::string first = "1,0,0,1,1,1,0,-804.608442\n";
  const std::string last = "1,1,1,0,-1,0.5,-0.6931471805599453,-0.6931471805599453\n";
  write(conditions, "match_id,z\n1,-1\n0,1\n");
  write(path, header + last + first);
  const auto score = [&] { return evaluateIntegratedOnline(path, 1, matches, conditions); };
  near(score().logLoss, (804.608442 + std::log(2.0)) / 2);
  near(score().brier, 0.625);
  rejects([&] { evaluateIntegratedOnline(path, 1, matches, std::nullopt); });
  rejects([&] { evaluateIntegratedOnline(path, 1, matches, "missing.csv"); });
  for (const auto& malformed : {first, first + first, "1,0,1,0,1,1,0,-800\n" + last,
         "1,0,0,1,1,0.5,0,0\n" + last, "1,0,0,1,1,0.8,-1.6094379124341003,-0.2231435513142097\n" + last}) {
    write(path, header + malformed);
    rejects(score);
  }
  write(path, header + "1,0,0,1,1,1,0,-804.608442\n1,1,1,0,1,0.5,-0.6931471805599453,-0.6931471805599453\n");
  write(conditions, "match_id,z\n0,1\n");
  rejects(score);
  write(conditions, "match_id,z\n0,1\n1,1\n");
  near(score().brier, 0.625);
}

void testPairMse() {
  const fs::path run = "runs/run_0001";
  fs::create_directories(run);
  write(run / "players.csv", "player_id\n0\n1\n");
  const auto positive = (run / "ground_truth_positive.csv").string();
  const auto negative = (run / "ground_truth_negative.csv").string();
  write(positive, "player_a,player_b,p_a_wins\n0,1,0.75\n");
  write(negative, "player_a,player_b,p_a_wins\n0,1,0.25\n");
  const project10::io::EvaluationContext config{1, 2, 1, 1, true, "S1", {}};
  const std::string header = "run_id,matches_per_player,player_a,player_b,";
  const std::string predictions = "predictions.csv";
  for (const bool useSide : {false, true}) {
    const auto csv = useSide ? "z,predicted_p_a_wins\n1,1,0,1,-1,0.75\n1,1,0,1,1,0.25\n"
                             : "predicted_p_a_wins\n1,1,0,1,0.5\n";
    write(predictions, header + csv);
    const auto pair = evaluateIntegratedPairs(predictions, positive, negative, 1, 2, 1, 1);
    const auto conditional = calculateFileMse(config, predictions, useSide).at(0).mse;
    near(pair.marginalMse.at(0).mse, 0);
    near(pair.hiddenMseFloor, 0.0625);
    near(conditional, useSide ? 0.25 : pair.marginalMse.at(0).mse + pair.hiddenMseFloor);
  }
  write(predictions, header + "predicted_p_a_wins\n1,1,0,1,0.25\n");
  const auto pair = evaluateIntegratedPairs(predictions, positive, negative, 1, 2, 1, 1);
  near(calculateFileMse(config, predictions, false).at(0).mse, pair.marginalMse.at(0).mse + pair.hiddenMseFloor);
  write(predictions, header + "z,predicted_p_a_wins\n1,1,0,1,-1,0.25\n");
  rejects([&] { evaluateIntegratedPairs(predictions, positive, negative, 1, 2, 1, 1); });
}

void testPaired() {
  const auto paired = summarizePairedMetrics({{3, 0.25}, {1, 0.5}}, {{1, 0.25}, {3, 0.75}});
  near(paired.differences.at(0).value, 0.25);
  near(paired.differences.at(1).value, -0.5);
  near(paired.mean, -0.125);
  near(paired.sampleStddev.value(), std::sqrt(0.28125));
  near(paired.reference95.value().upper, -0.125 + 12.7062047361747 * 0.375, 1e-10);
  if (paired.improvements != 1) throw std::runtime_error("wrong number of improved seeds");

  const auto five = summarizePairedMetrics({{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}},
                                          {{4, 0}, {3, 0}, {2, 0}, {1, 0}, {0, 0}});
  near(five.reference95.value().lower, 2.0 - 2.7764451052 * std::sqrt(0.5), 1e-8);
  near(five.reference95.value().upper, 2.0 + 2.7764451052 * std::sqrt(0.5), 1e-8);
  const auto single = summarizePairedMetrics({{1, 0.25}}, {{1, 0.0}});
  if (single.sampleStddev || single.reference95) throw std::runtime_error("unexpected interval for one sample");
  rejects([] { summarizePairedMetrics({{1, 0.25}}, {{3, 0.25}}); });
  rejects([] { summarizePairedMetrics({{1, 0.25}, {1, 0.5}}, {{1, 0.0}, {3, 0.0}}); });
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) return 1;
  try {
    fs::create_directories(argv[1]);
    fs::current_path(argv[1]);
    testOnline();
    testPairMse();
    testPaired();
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
