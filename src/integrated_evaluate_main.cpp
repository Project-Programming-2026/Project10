#include "project10/evaluation/files.hpp"
#include "project10/evaluation/integrated_online.hpp"
#include "project10/evaluation/run.hpp"
#include "project10/io/csv.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
namespace fs = std::filesystem;
namespace ev = project10::evaluation;
namespace io = project10::io;
using nlohmann::json;
constexpr auto usage =
  "project10_integrated_evaluate run <name> <run-id> <predictions.csv> [--online <online.csv> signed|hidden]\n"
  "project10_integrated_evaluate paired <name> <candidate.csv> <baseline.csv>";

int parseRunID(std::string_view input) {
  int id = -1;
  const auto end = input.data() + input.size();
  const auto result = std::from_chars(input.data(), end, id);
  if (result.ec != std::errc{} || result.ptr != end || id < 0)
    throw std::invalid_argument("run IDは0以上の整数で指定してください。");
  return id;
}

std::string regularPath(const fs::path& path) {
  if (!fs::is_regular_file(fs::symlink_status(path)))
    throw std::invalid_argument("入力には通常のファイルが必要です: " + path.string());
  return fs::absolute(path).lexically_normal().string();
}

json rankReport(const io::EvaluationContext& config, const fs::path& directory,
                const fs::path& predictions, bool conditional) {
  auto latent = io::readLatentParametersCsv(regularPath(directory / "latent_parameters.csv"), config.numPlayers);
  if (std::all_of(latent.begin(), latent.end(), [&](double theta) { return theta == latent.front(); }))
    return {{"status", "missing"}, {"reason", "潜在能力が全員同一で、正規化重み付きKendall距離の分母が0です。"}};
  ev::RankingEvaluator ranking(config.runID, config.matchesPerPlayer, config.interval,
    std::move(latent), conditional);
  if (conditional) io::readConditionalPredictionsCsv(predictions.string(), ranking);
  else io::readPredictionsCsv(predictions.string(), ranking);
  json points = json::array();
  for (const auto& row : ranking.finish())
    points.push_back({{"matches_per_player", row.matchesPerPlayer}, {"kendall_distance", row.kendallDistance},
      {"weighted_kendall_distance", row.weightedKendallDistance},
      {"normalized_weighted_kendall_distance", row.normalizedWeightedKendallDistance}});
  return {{"status", "ok"}, {"definition", ev::kRankingDefinition}, {"checkpoints", points}};
}

json evaluateRun(const std::string& name, int runID, const fs::path& predictions,
                 const std::optional<fs::path>& online, bool hidden) {
  const ev::FileComparison comparison({{"integrated", runID, predictions}}, name);
  const auto& config = comparison.contexts.front();
  if (!config.conditional)
    throw std::invalid_argument("先後別の真値がある比較runを指定してください。");
  const auto directory = fs::path("runs") / io::runDirectoryName(runID);
  const auto predPath = fs::absolute(predictions).lexically_normal().string();
  const bool conditional = io::hasConditionalPredictions(predPath);
  if (online && conditional == hidden)
    throw std::invalid_argument("--onlineの指定は予測CSVの列形式に合わせてください。6列ならsigned、5列ならhiddenです。");
  const auto pairs = ev::evaluateIntegratedPairs(predPath, regularPath(directory / "ground_truth_positive.csv"),
    regularPath(directory / "ground_truth_negative.csv"), runID, config.numPlayers, config.matchesPerPlayer, config.interval);
  const auto conditionalMse = ev::calculateFileMse(config, predictions, conditional);
  json checkpoints = json::array();
  for (std::size_t i = 0; i < pairs.marginalMse.size(); ++i)
    checkpoints.push_back({{"matches_per_player", pairs.marginalMse[i].matchesPerPlayer},
      {"marginal_mse", pairs.marginalMse[i].mse}, {"conditional_mse", conditionalMse[i].mse}});

  json trialMetrics = nullptr;
  if (online) {
    const auto onlinePath = regularPath(*online);
    const auto schedule = io::loadRatingConfig(runID, "TrueSkill", "runs", false, true);
    auto matches = io::readMatchesCsv(regularPath(directory / "matches.csv"),
      config.numPlayers, config.matchesPerPlayer, schedule.period);
    std::optional<std::string> conditions;
    if (!hidden) conditions = regularPath(directory / "conditions.csv");
    const auto metrics = ev::evaluateIntegratedOnline(onlinePath, runID, std::move(matches), conditions);
    trialMetrics = {{"input", onlinePath}, {"side_mode", hidden ? "hidden" : "signed"},
      {"log_loss", metrics.logLoss}, {"brier", metrics.brier}};
  }

  return {{"run_id", runID}, {"predictions", predPath}, {"checkpoints", checkpoints},
    {"hidden_mse_floor", pairs.hiddenMseFloor}, {"online", trialMetrics},
    {"ranking", rankReport(config, directory, predictions, conditional)}};
}

json compareSeeds(const fs::path& candidate, const fs::path& baseline) {
  const auto candidatePath = regularPath(candidate), baselinePath = regularPath(baseline);
  const auto metrics = ev::summarizePairedMetrics(io::readSeedMetricsCsv(candidatePath), io::readSeedMetricsCsv(baselinePath));
  json differences = json::array(), interval = nullptr, sd = nullptr;
  for (const auto& row : metrics.differences) differences.push_back({{"seed", row.seed}, {"difference", row.value}});
  if (metrics.reference95)
    interval = {{"lower", metrics.reference95->lower}, {"upper", metrics.reference95->upper}};
  if (metrics.sampleStddev) sd = *metrics.sampleStddev;
  return {{"candidate", candidatePath}, {"baseline", baselinePath}, {"count", differences.size()},
    {"differences", differences}, {"mean", metrics.mean}, {"sample_stddev", sd},
    {"improvements", metrics.improvements}, {"reference_95_t_interval", interval}};
}

fs::path save(const std::string& name, const json& report) {
  const auto content = report.dump(2);
  ev::ComparisonOutput output(name, {"summary.json", "summary.tmp"});
  const auto temporary = output.path / "summary.tmp", destination = output.path / "summary.json";
  std::ofstream file(temporary);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file << content << '\n';
  file.close();
  fs::rename(temporary, destination);
  output.complete();
  return destination;
}
}  // namespace

int main(int argc, char** argv) {
  try {
    const std::string_view command = argc > 1 ? argv[1] : "";
    if (argc == 2 && command == "--help") {
      std::cout << usage << '\n';
      return 0;
    }
    json report;
    if (command == "paired" && argc == 5) {
      report = compareSeeds(argv[3], argv[4]);
    } else if (command == "run" && (argc == 5 || argc == 8)) {
      std::optional<fs::path> online;
      bool hidden = false;
      if (argc == 8) {
        const std::string_view mode = argv[7];
        if (std::string_view(argv[5]) != "--online" || (mode != "signed" && mode != "hidden"))
          throw std::invalid_argument(usage);
        online = argv[6];
        hidden = mode == "hidden";
      }
      report = evaluateRun(argv[2], parseRunID(argv[3]), argv[4], online, hidden);
    } else {
      throw std::invalid_argument(usage);
    }
    report["operation"] = command;
    report["schema_version"] = 1;
    std::cout << save(argv[2], report).string() << '\n';
  } catch (const std::exception& error) {
    std::cerr << "エラー: " << error.what() << '\n';
    return 1;
  }
}
