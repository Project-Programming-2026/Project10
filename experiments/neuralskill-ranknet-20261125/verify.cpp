#include "project10/io/csv.hpp"
#include "nlohmann/json.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

void near(double actual, double expected) {
  if (!std::isfinite(actual) || std::abs(actual - expected) > 1e-12) {
    throw std::runtime_error("保存済みの実験結果と一致しません。");
  }
}

void compareModel(const fs::path& saved, const fs::path& replayed) {
  const auto a = nlohmann::json::parse(std::ifstream(saved));
  const auto b = nlohmann::json::parse(std::ifstream(replayed));
  if (a.at("uses_side") != b.at("uses_side") || a.at("training_run") != b.at("training_run") ||
      a.at("weights").size() != b.at("weights").size()) {
    throw std::runtime_error("再学習したモデルの設定が一致しません。");
  }
  near(b.at("training_log_loss"), a.at("training_log_loss"));
  for (std::size_t i = 0; i < a.at("weights").size(); ++i) near(b.at("weights")[i], a.at("weights")[i]);
}

std::vector<project10::evaluation::MseResult> evaluate(
  const fs::path& input, const fs::path& truth, int run, int interval
) {
  using project10::evaluation::MseEvaluator;
  MseEvaluator positive(run, 200, interval,
    project10::io::readGroundTruthCsv((truth / "ground_truth_positive.csv").string(), 120));
  MseEvaluator negative(run, 200, interval,
    project10::io::readGroundTruthCsv((truth / "ground_truth_negative.csv").string(), 120));
  if (project10::io::hasConditionalPredictions(input.string())) {
    project10::io::readConditionalPredictionsCsv(input.string(), positive, negative);
  } else {
    project10::io::readPredictionsCsv(input.string(), positive);
    project10::io::readPredictionsCsv(input.string(), negative);
  }
  auto result = positive.finish();
  const auto other = negative.finish();
  for (std::size_t i = 0; i < result.size(); ++i) result[i].mse = (result[i].mse + other[i].mse) / 2;
  return result;
}

int main(int argc, char** argv) {
  try {
    if (argc != 2 && argc != 3) throw std::runtime_error("展開先と、必要なら再実行先を指定してください。");
    const fs::path saved = argv[1], replay = argc == 3 ? argv[2] : "";
    const char* scenarios[] = {"probit_s0", "logistic_s0", "probit_s1"};
    double totalBasic = 0, totalEnhanced = 0;
    std::cout << std::setprecision(17) << "scenario,basic_mean_mse,enhanced_mean_mse,relative_change\n";
    for (int group = 0; group < 3; ++group) {
      const int training = 1300 + group * 10;
      if (!replay.empty()) {
        const auto name = "run_" + std::to_string(training);
        for (const auto* variant : {"basic", "enhanced"}) {
          const auto file = std::string("ranknet_") + variant + ".json";
          compareModel(saved / "models" / name / file, replay / "skill/runs" / name / file);
        }
        compareModel(saved / "models" / name / "ranknet_enhanced.json",
                     replay / "skill/runs" / name / "neuralskill_neural.json");
      }
      double means[2]{};
      for (int trial = 1; trial <= 8; ++trial) {
        const int run = training + trial;
        const auto name = "run_" + std::to_string(run);
        for (int variant = 0; variant < 2; ++variant) {
          const auto expected = project10::io::readMseCsv(
            (saved / "evaluation" / name / (variant == 0 ? "series_0001_mse.csv" : "series_0002_mse.csv")).string(),
            run, 200, 10);
          const auto filename = variant == 0 ? "ranknet_basic.csv" : "ranknet_enhanced.csv";
          const auto input = replay.empty() ? saved / "predictions" / name / filename :
            replay / "skill/runs" / name / filename;
          const auto actual = evaluate(input, saved / "inputs" / name, run, replay.empty() ? 200 : 10);
          for (std::size_t i = 0; i < actual.size(); ++i) near(actual[i].mse,
            replay.empty() ? expected.back().mse : expected[i].mse);
          means[variant] += actual.back().mse / 8;
          if (!replay.empty() && variant == 1) {
            const auto integrated = evaluate(replay / "skill/runs" / name / "neuralskill_neural.csv",
                                             saved / "inputs" / name, run, 10);
            for (std::size_t i = 0; i < expected.size(); ++i) near(integrated[i].mse, expected[i].mse);
          }
        }
      }
      std::cout << scenarios[group] << ',' << means[0] << ',' << means[1] << ',' << means[1] / means[0] - 1 << '\n';
      totalBasic += means[0];
      totalEnhanced += means[1];
    }
    std::cout << "equal_weight," << totalBasic / 3 << ',' << totalEnhanced / 3 << ','
              << totalEnhanced / totalBasic - 1 << '\n';
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
