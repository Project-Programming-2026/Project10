#include "project10/evaluation/plot.hpp"
#include "project10/io/csv.hpp"
#include "project10/io/sha256.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>
#include <fstream>
#include <map>
#include <stdexcept>

namespace project10::evaluation {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;

constexpr const char* rainbowColors[] = {
  "#BA2531", "#C45818", "#A37700", "#4E832B", "#007DA6", "#3F50AB", "#8837A0"
};

const std::map<std::string, const char*> conditions{
  {"S0-uniform_random", "S0 (B=0) - Uniform random"},
  {"S0-glicko2_skill", "S0 (B=0) - Glicko-2 skill matching"},
  {"S1-uniform_random", "S1 (B=1) - Uniform random"},
  {"S1-glicko2_skill", "S1 (B=1) - Glicko-2 skill matching"}
};

std::string methodLabel(const std::string& method) {
  const std::map<std::string, const char*> labels{
    {"AdvantageElo", "Advantage-Elo"}, {"Glicko2", "Glicko-2"},
    {"rankedGlicko2", "Ranked Glicko-2"}, {"TrueSkillSide", "TrueSkill (side-aware)"},
    {"NeuralSkillProbit", "NeuralSkill Probit"}, {"NeuralSkillLogistic", "NeuralSkill Logistic"}
  };
  const auto label = labels.find(method);
  return label == labels.end() ? method : label->second;
}

}  // namespace

void plotExperimentSummary(const fs::path& source, const fs::path& output,
  const std::vector<std::string>& methods, bool rainbow, bool png, const std::string& gnuplot,
  const std::string& titlePrefix) {
  if (methods.empty() || (rainbow && methods.size() > std::size(rainbowColors)))
    throw std::invalid_argument("--methodを指定してください。--rainbowでは最大7手法です。");
  if (!fs::is_directory(fs::symlink_status(source)))
    throw std::invalid_argument("集計先には通常のディレクトリを指定してください。");
  const auto relative = fs::weakly_canonical(output).lexically_relative(fs::canonical(source));
  if (!relative.empty() && *relative.begin() != "..")
    throw std::invalid_argument("集計元とは別のディレクトリに出力してください。");

  const auto csv = source / "summary.csv";
  const auto manifest = source / "manifest.json";
  if (!fs::is_regular_file(fs::symlink_status(csv)) || !fs::is_regular_file(fs::symlink_status(manifest)))
    throw std::invalid_argument("集計元にsummary.csvとmanifest.jsonが必要です。");
  const auto digest = io::sha256File(csv);
  std::ifstream saved(manifest);
  const auto provenance = json::parse(saved);
  if (provenance.at("status") != "success" || provenance.at("files").at("summary.csv") != digest)
    throw std::runtime_error("summary.csvのSHA-256が集計manifestと一致しません。");

  std::map<std::string, std::size_t> columns;
  std::vector<MetricSeries> series;
  json styles = json::array();
  for (const auto& method : methods) {
    const auto i = series.size();
    if (!columns.emplace(method, i).second) throw std::invalid_argument("手法名が重複しています: " + method);
    series.push_back({methodLabel(method), {}, rainbow ? rainbowColors[i] : ""});
    styles.push_back({{"method", method}, {"line_color", series.back().color}});
  }
  std::map<std::string, std::vector<MetricPlot>> plots;
  for (const auto& [condition, label] : conditions) {
    plots[condition] = {{"conditional_mse", "Conditional MSE", series},
      {"normalized_weighted_kendall", "Normalized weighted Kendall distance", series,
       "Undefined: all latent abilities are equal"}};
  }
  io::consumeExperimentSummaryCsv(csv.string(), [&](const io::ExperimentSummaryRow& row) {
    const auto column = columns.find(row.method);
    if (column == columns.end()) return;
    auto& byMetric = plots.at(row.condition);
    for (auto& plot : byMetric) {
      if (row.metric != plot.stem) continue;
      auto& points = plot.series[column->second].points;
      if ((!points.empty() && row.matchesPerPlayer <= points.back().matchesPerPlayer) ||
          (row.mean && (*row.mean < 0.0 || *row.mean > 1.0)))
        throw std::invalid_argument("集計CSVの評価時点または平均が不正です。");
      points.push_back({row.matchesPerPlayer, row.mean});
    }
  });
  if (io::sha256File(csv) != digest) throw std::runtime_error("読み込み中にsummary.csvが変更されました。");

  const auto& schedule = plots.begin()->second.front().series.front().points;
  for (const auto& [condition, byMetric] : plots) {
    for (const auto& plot : byMetric) {
      for (const auto& method : plot.series) {
        const auto& points = method.points;
        if (points.empty() || points.size() != schedule.size() ||
            !std::equal(points.begin(), points.end(), schedule.begin(), [](const auto& a, const auto& b) {
              return a.matchesPerPlayer == b.matchesPerPlayer;
            }))
          throw std::invalid_argument("集計CSVに手法の評価時点が揃っていません: " + condition + " " + method.algorithm);
      }
    }
  }

  if (!fs::create_directory(output)) throw std::runtime_error("描画先がすでに存在します。");
  try {
    const auto prefix = titlePrefix.empty() ? std::string{} : titlePrefix + " - ";
    for (const auto& [condition, byMetric] : plots)
      plotMetrics(output / condition, prefix + conditions.at(condition) + " (cohort means)", byMetric, png, gnuplot);
    const json info{{"schema_version", 1}, {"status", "success"}, {"source", fs::absolute(csv).string()},
      {"source_sha256", digest}, {"methods", styles}, {"png", png}, {"title_prefix", titlePrefix}};
    std::ofstream file(output / "manifest.json", std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file << info.dump(2) << '\n';
    file.close();
  } catch (...) {
    std::error_code ignored;
    fs::remove_all(output, ignored);
    throw;
  }
}

}  // namespace project10::evaluation
