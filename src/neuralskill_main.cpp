#include "project10/io/config.hpp"
#include "project10/io/csv.hpp"
#include "project10/io/run_lock.hpp"
#include "project10/ratings/neuralskillv2.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace {

namespace fs = std::filesystem;
using project10::ratings::NeuralSkillModel;
using project10::ratings::RankNetModel;
using project10::ratings::TrainingDevice;
using project10::ratings::UpdateScope;
using project10::ratings::WinCurve;
using json = nlohmann::json;

WinCurve curveOf(std::string_view name) {
  if (name == "probit") return WinCurve::Probit;
  if (name == "logistic") return WinCurve::Logistic;
  if (name == "neural") return WinCurve::Neural;
  throw std::invalid_argument("NeuralSkillの勝率曲線はprobit、logistic、neuralのいずれかです。");
}

TrainingDevice readTrainingDevice(std::string_view value) {
  if (value == "auto") return TrainingDevice::Auto;
  if (value == "cpu") return TrainingDevice::Cpu;
  if (value == "cuda") return TrainingDevice::Cuda;
  throw std::invalid_argument("--deviceにはauto、cpu、cudaのいずれかを指定してください。");
}

int readRunId() {
  std::string line;
  std::getline(std::cin, line);
  std::istringstream input(line);
  int runID;
  if (!(input >> runID) || runID < 0 || !(input >> std::ws).eof()) {
    throw std::invalid_argument("run IDを0以上の整数で指定してください。");
  }
  return runID;
}

void requireRegularFile(const fs::path& path) {
  if (!fs::is_regular_file(fs::symlink_status(path))) {
    throw std::invalid_argument("NeuralSkillの入力は通常のファイルで指定してください: " + path.string());
  }
}

json readModel(const fs::path& path) {
  requireRegularFile(path);
  std::ifstream file(path, std::ios::binary);
  file.imbue(std::locale::classic());
  if (!file) throw std::runtime_error("NeuralSkillのモデルを読み込めません。");
  std::vector<std::set<std::string>> objectKeys;
  const auto saved = json::parse(file, [&objectKeys](int, json::parse_event_t event, json& value) {
    if (event == json::parse_event_t::object_start) objectKeys.emplace_back();
    else if (event == json::parse_event_t::object_end) objectKeys.pop_back();
    else if (event == json::parse_event_t::key &&
             !objectKeys.back().insert(value.get_ref<const std::string&>()).second) {
      throw std::invalid_argument("NeuralSkillのモデルのキーが重複しています。");
    }
    return true;
  });
  if (file.bad()) throw std::runtime_error("NeuralSkillのモデルを読み込めません。");
  if (!saved.is_object() || !saved.at("uses_side").is_boolean() ||
      (!saved.contains("weights") && !saved.at("curve").is_string())) {
    throw std::invalid_argument("NeuralSkillのモデルの項目の型が不正です。");
  }
  for (const auto* field : {"slope", "bend", "side", "training_log_loss"}) {
    if (std::string_view(field) == "training_log_loss") {
      if (!saved.contains(field)) continue;
    } else if (saved.contains("weights")) {
      continue;
    }
    const auto& value = saved.at(field);
    if (!value.is_number() || !std::isfinite(value.get<double>())) {
      throw std::invalid_argument(std::string("NeuralSkillのモデルの") + field + "は有限な数値で指定してください。");
    }
  }
  return saved;
}

int readModelInteger(const json& saved, const char* field) {
  const auto& value = saved.at(field);
  const auto maximum = std::numeric_limits<int>::max();
  if (!value.is_number_integer() ||
      (value.is_number_unsigned() ? value.get<std::uint64_t>() > static_cast<std::uint64_t>(maximum) :
       value.get<std::int64_t>() < 0 || value.get<std::int64_t>() > maximum)) {
    throw std::invalid_argument(std::string("NeuralSkillのモデルの") + field + "はintの範囲の0以上の整数で指定してください。");
  }
  return value.get<int>();
}

}

int main(int argc, char** argv) {
  try {
    const bool fit = argc >= 3 && std::string_view(argv[1]) == "fit";
    const bool propagate = argc == 4 && std::string_view(argv[3]) == "--propagate";
    const bool weighted = argc == 4 && std::string_view(argv[3]) == "--weighted";
    const bool predict = (argc == 3 || propagate || weighted) && std::string_view(argv[1]) == "predict";
    if (!fit && !predict) {
      throw std::invalid_argument(
        "使い方: project10_neuralskill fit <probit|logistic|neural> [--side] [--device auto|cpu|cuda (logistic/neural専用)] または "
        "predict <model.json> [--propagate|--weighted]");
    }
    bool usesSide = false;
    std::optional<TrainingDevice> device;
    if (fit) {
      for (int i = 3; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--side" && !usesSide) {
          usesSide = true;
        } else if (option == "--device" && !device && i + 1 < argc &&
                   (std::string_view(argv[2]) == "logistic" || std::string_view(argv[2]) == "neural")) {
          device = readTrainingDevice(argv[++i]);
        } else {
          throw std::invalid_argument("不正な学習オプションです: " + std::string(option));
        }
      }
    }
    const int runID = readRunId();
    const auto run = fs::path("runs") / project10::io::runDirectoryName(runID);
    if (!fs::is_directory(fs::symlink_status(run))) {
      throw std::runtime_error("実行結果の保存先が通常のディレクトリではありません。");
    }
    const auto lockPath = fs::path("runs") / ("." + run.filename().string() + ".lock");
    const project10::io::RunLock lock(lockPath);
    const auto config = project10::io::loadTrueSkillConfig(runID);
    NeuralSkillModel model;
    std::optional<RankNetModel> ranknet;
    std::string name = argv[2];
    if (fit) {
      if (name == "neural") {
        ranknet.emplace();
        ranknet->usesSide = usesSide;
      } else {
        model.curve = curveOf(name);
        model.usesSide = usesSide;
      }
    } else {
      const auto saved = readModel(argv[2]);
      if (readModelInteger(saved, "version") != 1 || readModelInteger(saved, "training_run") == runID) {
        throw std::invalid_argument("対応する版のモデルを使用し、学習runと評価runを分けてください。");
      }
      const bool isRankNet = saved.contains("weights");
      if (saved.contains("algorithm") && saved.at("algorithm") != (isRankNet ? "ranknet" : "neuralskill")) {
        throw std::invalid_argument("モデルの種類と保存されたパラメータが一致しません。");
      }
      if (isRankNet) {
        const auto& weights = saved.at("weights");
        if (!weights.is_array() || weights.size() != RankNetModel{}.weights.size()) {
          throw std::invalid_argument("RankNetのモデルの重みの数が不正です。");
        }
        for (const auto& weight : weights) {
          if (!weight.is_number() || !std::isfinite(weight.get<double>())) {
            throw std::invalid_argument("RankNetのモデルの重みは有限な数値で指定してください。");
          }
        }
        if (!saved.at("uses_trueskill").is_boolean() || !saved.at("uses_trueskill").get<bool>()) {
          throw std::invalid_argument("TrueSkillの特徴を使う改良版RankNetのモデルが必要です。");
        }
        ranknet.emplace(RankNetModel{weights.get<decltype(RankNetModel{}.weights)>(),
                                    saved.at("uses_side").get<bool>()});
        name = "neural";
      } else {
        name = saved.at("curve").get<std::string>();
        model = {curveOf(name), saved.at("uses_side").get<bool>(), saved.at("slope").get<double>(),
                 saved.at("bend").get<double>(), saved.at("side").get<double>()};
      }
    }
    if (ranknet && (propagate || weighted)) {
      throw std::invalid_argument("RankNetでは--propagateと--weightedを使用できません。");
    }
    const auto suffix = weighted ? "_weighted" : propagate ? "_linked" : "";
    const auto filename = "neuralskill_" + name + suffix + (fit ? ".json" : ".csv");
    const auto output = run / filename;
    if (fs::exists(fs::symlink_status(output))) {
      throw std::runtime_error("NeuralSkillの出力先がすでに存在します。");
    }
    project10::io::validatePlayersCsv((run / "players.csv").string(), config.numPlayers);
    auto matches = project10::io::readMatchesCsv(
      (run / "matches.csv").string(), config.numPlayers, config.matchesPerPlayer, config.period);
    if (ranknet ? ranknet->usesSide : model.usesSide) {
      const auto path = run / "conditions.csv";
      if (!fs::is_regular_file(fs::symlink_status(path))) {
        throw std::runtime_error("先後を使うNeuralSkillにはconditions.csvが必要です。");
      }
      project10::io::readConditionsCsv(path.string(), matches);
    }
    const auto weights = weighted ? project10::io::readMatchWeightsCsv((run / "weights.csv").string(), matches)
                                  : std::vector<double>{};
    const auto scope = propagate || weighted ? UpdateScope::Linked : UpdateScope::Pair;

    const auto temporary = lockPath / filename;
    double logLoss;
    try {
      std::ofstream file(temporary);
      if (!file) throw std::runtime_error("NeuralSkillの一時ファイルを開けません。");
      if (ranknet && fit) {
        const auto result = project10::ratings::fitRankNet(config.numPlayers, matches,
          ranknet->usesSide, device.value_or(TrainingDevice::Auto));
        logLoss = result.logLoss;
        const auto* backend = result.usedCuda ? "cuda" : "cpu";
        const json saved{{"version", 1}, {"algorithm", "ranknet"}, {"training_run", runID},
                         {"curve", "neural"},
                         {"weights", result.model.weights}, {"uses_side", ranknet->usesSide},
                         {"uses_trueskill", true}, {"training_log_loss", logLoss},
                         {"training_backend", backend}};
        file << saved.dump(2) << '\n';
      } else if (ranknet) {
        logLoss = project10::ratings::writeRankNetPredictions(file, runID, config.numPlayers,
                                                              config.interval, matches, *ranknet);
      } else if (fit) {
        const auto result = project10::ratings::fitNeuralSkill(config.numPlayers, matches,
          model.curve, model.usesSide, device.value_or(TrainingDevice::Auto));
        const auto& trained = result.model;
        logLoss = result.logLoss;
        const auto* backend = result.usedCuda ? "cuda" : "cpu";
        const json saved{{"version", 1}, {"training_run", runID}, {"curve", name},
                         {"uses_side", trained.usesSide}, {"slope", trained.slope}, {"bend", trained.bend},
                         {"side", trained.side}, {"training_log_loss", logLoss}, {"training_backend", backend}};
        file << saved.dump(2) << '\n';
      } else {
        logLoss = project10::ratings::writeNeuralSkillPredictions(file, runID, config.numPlayers,
                                                                 config.interval, matches, model, scope, weights);
      }
      file.close();
      if (!file) throw std::runtime_error("NeuralSkillの出力を書き込めません。");
      fs::create_hard_link(temporary, output);
    } catch (...) {
      std::error_code ignored;
      fs::remove(temporary, ignored);
      throw;
    }
    std::error_code error;
    fs::remove(temporary, error);
    if (error) std::cerr << "一時ファイルを削除できません: " << temporary.string() << '\n';
    std::cout << "log_loss=" << std::setprecision(17) << logLoss << '\n';
  } catch (const std::exception& error) {
    std::cerr << "エラー: " << error.what() << '\n';
    return 1;
  }
}
