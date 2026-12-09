#include "experiment.hpp"
#include "experiment_metrics.hpp"
#include "project10/evaluation/experiment.hpp"
#include "project10/io/run_lock.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <stdexcept>

namespace project10::experiment {
namespace {
using evaluation::SeedMetric;
using Checkpoints = std::map<int, std::vector<SeedMetric>>;
using Metrics = std::map<std::string, Checkpoints>;
using Methods = std::map<std::string, Metrics>;

struct ConditionResults {
  Methods methods;
  std::set<int> cohorts;
};

json readResult(int id, const Config& training) {
  const auto directory = runDirectory(id);
  const auto config = load(id);
  const auto manifest = readJson(directory / "manifest.json");
  verifyTree(directory, manifest);
  const auto& identity = manifest.at("identity");
  if (manifest.at("producer") != "project10_run --experiment" ||
      manifest.at("config") != json::parse(config.simulation.sourceText) ||
      manifest.at("inputs").at("config.json") !=
        hashFile(fs::path("configs") / directory.filename() / "config.json") ||
      identity.at("run_id") != id || identity.at("preset") != training.preset ||
      identity.at("base_run") != training.base || identity.at("cohort") != config.condition.cohort ||
      identity.at("role") != config.condition.role || identity.at("ability_seed") != config.simulation.abilitySeed ||
      config.simulation.winModel != training.simulation.winModel)
    throw std::runtime_error("実験設定とrunのmanifestが一致しません: " + directory.string());
  return manifest;
}

double finite(const json& value) {
  if (!value.is_number() || !std::isfinite(value.get<double>()))
    throw std::runtime_error("集計する指標値は有限な数値で指定してください。");
  return value.get<double>();
}

void addRun(ConditionResults& group, const json& result, const Config& c) {
  if (!group.cohorts.insert(c.condition.cohort).second)
    throw std::runtime_error("集計対象の条件に同じ集団が重複しています。");
  for (const auto& [method, data] : result.at("methods").items()) {
    if (data.at("compatibility_only") == true) continue;
    const auto& points = data.at("metrics");
    const auto expected = c.schedule.matchesPerPlayer / c.schedule.interval;
    if (points.size() != static_cast<std::size_t>(expected))
      throw std::runtime_error("集計対象の評価時点が不足しています。");
    // 欠測だけの指標も列に残す。標本数は有効な集団の件数を記録する。
    for (int i = 0; i < expected; ++i) {
      const auto& point = points.at(i);
      const int round = (i + 1) * c.schedule.interval;
      if (point.at("matches_per_player") != round)
        throw std::runtime_error("集計対象の評価時点が設定と一致しません。");
      for (const auto& metric : kMetrics) {
        const auto& value = point.at(metric.key);
        auto& values = group.methods[method][metric.key][round];
        if (!value.is_null()) values.push_back({c.simulation.abilitySeed, finite(value)});
      }
    }
  }
}

std::ofstream table(const fs::path& path, const char* header) {
  std::ofstream file(path, std::ios::binary);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file.imbue(std::locale::classic());
  file << std::setprecision(std::numeric_limits<double>::max_digits10) << header << '\n';
  return file;
}

void cell(std::ostream& out, const std::optional<double>& x) {
  if (x) out << *x;
  else out << "NA";
}

bool p0Method(const std::string& method) {
  return std::find(std::begin(kP0Methods), std::end(kP0Methods), method) != std::end(kP0Methods);
}

void draw(const fs::path& folder, const std::string& group, const Options& opt,
          const std::vector<evaluation::MetricPlot>& all) {
  evaluation::plotMetrics(folder / opt.name, group + " (cohort means)", all, opt.png, opt.gnuplot);
  for (const std::string subset : {"p0", "existing", "integrated"}) {
    auto plots = all;
    for (auto& plot : plots) {
      plot.series.erase(std::remove_if(plot.series.begin(), plot.series.end(), [&](const auto& series) {
        const bool integrated = series.algorithm.rfind("Integrated-", 0) == 0;
        if (subset == "p0") return !p0Method(series.algorithm);
        return subset == "integrated" ? !integrated : integrated;
      }), plot.series.end());
    }
    evaluation::plotMetrics(folder / (opt.name + "-" + subset), group + " (" + subset + ")", plots, opt.png, opt.gnuplot);
  }
}

void report(const fs::path& directory, const std::map<std::string, ConditionResults>& groups,
            int finalRound, const Options& opt) {
  constexpr auto header = "condition,method,metric,matches_per_player,n,mean,sd,t95_lower,t95_upper";
  auto summary = table(directory / "summary.csv", header);
  auto final = table(directory / "final.csv", header);
  auto pairs = table(directory / "paired.csv",
    "condition,method,baseline,metric,matches_per_player,n,mean_difference,sd,t95_lower,t95_upper,improvements");
  auto differences = table(directory / "paired_by_cohort.csv",
    "condition,method,baseline,metric,matches_per_player,ability_seed,difference");
  for (const auto& [group, result] : groups) {
    const auto folder = directory / group;
    fs::create_directory(folder);
    std::vector<evaluation::MetricPlot> plots;
    for (const auto& def : kMetrics) {
      auto plot = metricPlot(def);
      const auto& baseline = result.methods.at(kBaselineMethod).at(def.key);
      const auto& fixed = result.methods.at("Integrated-fixed").at(def.key);
      for (const auto& [method, metrics] : result.methods) {
        const auto& checkpoints = metrics.at(def.key);
        evaluation::MetricSeries series{method, {}};
        for (const auto& [round, samples] : checkpoints) {
          auto zeros = samples;
          for (auto& x : zeros) x.value = 0.0;
          std::optional<evaluation::PairedMetrics> stats;
          if (!samples.empty()) stats = evaluation::summarizePairedMetrics(samples, zeros);
          const std::optional<double> mean = stats ? std::optional<double>(stats->mean) : std::nullopt;
          series.points.push_back({round, mean});
          const auto writeSummary = [&](std::ostream& out) {
            out << group << ',' << method << ',' << def.key << ',' << round << ',' << samples.size() << ',';
            cell(out, mean); out << ',';
            cell(out, stats ? stats->sampleStddev : std::nullopt); out << ',';
            cell(out, stats && stats->reference95 ? std::optional<double>(stats->reference95->lower) : std::nullopt); out << ',';
            cell(out, stats && stats->reference95 ? std::optional<double>(stats->reference95->upper) : std::nullopt); out << '\n';
          };
          writeSummary(summary);
          if (round == finalRound) writeSummary(final);
          const auto writePairs = [&](const char* referenceName, const Checkpoints& reference) {
            std::vector<SeedMetric> a, b;
            const auto& values = reference.at(round);
            for (const auto& sample : samples) {
              const auto match = std::find_if(values.begin(), values.end(),
                [&](const auto& x) { return x.seed == sample.seed; });
              if (match != values.end()) {
                a.push_back(sample);
                b.push_back(*match);
              }
            }
            pairs << group << ',' << method << ',' << referenceName << ',' << def.key << ',' << round << ',' << a.size() << ',';
            if (a.empty()) {
              pairs << "NA,NA,NA,NA,NA\n";
              return;
            }
            const auto paired = evaluation::summarizePairedMetrics(a, b);
            pairs << paired.mean << ',';
            cell(pairs, paired.sampleStddev); pairs << ',';
            cell(pairs, paired.reference95 ? std::optional<double>(paired.reference95->lower) : std::nullopt); pairs << ',';
            cell(pairs, paired.reference95 ? std::optional<double>(paired.reference95->upper) : std::nullopt);
            pairs << ',' << paired.improvements << '\n';
            for (const auto& value : paired.differences)
              differences << group << ',' << method << ',' << referenceName << ',' << def.key << ','
                          << round << ',' << value.seed << ',' << value.value << '\n';
          };
          if (method != kBaselineMethod) writePairs(kBaselineMethod, baseline);
          if (method == "Integrated-adaptive" || method == "Integrated-zero-start")
            writePairs("Integrated-fixed", fixed);
        }
        plot.series.push_back(std::move(series));
      }
      plots.push_back(std::move(plot));
    }
    draw(folder, group, opt, plots);
  }
  summary.close(); final.close(); pairs.close(); differences.close();
}

}  // namespace

void summarize(int base, const Options& opt) {
  validateName(opt.name);
  const auto training = load(base);
  if (training.condition.cohort != 0) throw std::runtime_error("学習run IDを指定してください。");
  const auto conditions = plan(training.preset, base);
  const auto parent = fs::path("runs") / "experiments";
  if (!fs::is_directory(fs::symlink_status("runs")))
    throw std::runtime_error("runsには通常のディレクトリが必要です。");
  fs::create_directory(parent);
  if (!fs::is_directory(fs::symlink_status(parent)))
    throw std::runtime_error("集計先には通常のディレクトリが必要です。");
  const auto target = parent / io::runDirectoryName(base);
  const auto lockDir = parent / ("." + target.filename().string() + ".lock");
  const io::RunLock lock(lockDir);
  if (pathExists(target) && !opt.reuse) throw std::runtime_error("既存の集計は上書きできません。");
  const auto train = readJson(runDirectory(base) / "training_manifest.json");
  for (const auto& [file, hash] : train.at("inputs").items())
    if (hashFile(runDirectory(base) / file) != hash)
      throw std::runtime_error("学習履歴のSHA-256がmanifestと一致しません。");
  const auto development = readResult(base + 1, training);
  if (development.at("training") != train)
    throw std::runtime_error("開発runの学習manifestが一致しません。");
  std::map<std::string, ConditionResults> groups;
  std::map<int, json> cohortSeeds;
  std::set<std::string> historyHashes{train.at("inputs").at("matches.csv"),
                                     development.at("inputs").at("matches.csv")};
  std::set<std::string> latentHashes{train.at("inputs").at("latent_parameters.csv"),
                                    development.at("inputs").at("latent_parameters.csv")};
  json inputs, common;
  for (const auto& c : conditions) {
    if (std::string_view(c.role) != "evaluation") continue;
    const auto config = load(c.id);
    const auto result = readResult(c.id, training);
    const auto& inputsForRun = result.at("inputs");
    if (result.at("training") != train || !historyHashes.insert(inputsForRun.at("matches.csv")).second)
      throw std::runtime_error("学習manifestが一致しないか、対戦履歴が重複しています。");
    const auto& sc = result.at("config");
    const json cohort{{"seeds", sc.at("seeds")}, {"condition_seed", sc.at("comparison").at("condition_seed")},
                      {"latent_sha256", inputsForRun.at("latent_parameters.csv")}};
    const auto [previous, inserted] = cohortSeeds.emplace(c.cohort, cohort);
    if ((!inserted && previous->second != cohort) ||
        (inserted && !latentHashes.insert(inputsForRun.at("latent_parameters.csv")).second))
      throw std::runtime_error("集団内でシードが異なるか、独立集団の潜在能力が重複しています。");
    std::vector<std::string> keys;
    for (const auto& [method, _] : result.at("methods").items()) keys.push_back(method);
    const json runCommon{{"mode", result.at("mode")}, {"build", result.at("build")},
      {"models", result.at("models")}, {"ranked_reference", result.at("ranked_reference")}, {"methods", keys}};
    if (!common.is_null() && common != runCommon)
      throw std::runtime_error("集計対象の手法、ビルド、参照分布、学習モデルが一致しません。");
    if (common.is_null()) {
      common = runCommon;
      if (development.at("build") != result.at("build") || development.at("models") != result.at("models") ||
          development.at("mode") != result.at("mode") || development.at("ranked_reference") != result.at("ranked_reference"))
        throw std::runtime_error("開発runと評価runのビルド、手法、モデルまたは参照分布が一致しません。");
    }
    for (const auto* method : kP0Methods)
      if (!result.at("methods").contains(method))
        throw std::runtime_error("P0必須手法が不足しています。");
    inputs[io::runDirectoryName(c.id)] = hashFile(runDirectory(c.id) / "manifest.json");
    const auto group = config.simulation.scenario + (c.skill ? "-glicko2_skill" : "-uniform_random");
    addRun(groups[group], result, config);
  }
  inputs[io::runDirectoryName(base + 1)] = hashFile(runDirectory(base + 1) / "manifest.json");
  const json request{{"base_run", base}, {"preset", training.preset}, {"inputs", inputs},
    {"png", opt.png}, {"name", opt.name}, {"gnuplot", opt.gnuplot}};
  if (pathExists(target)) {
    const auto manifest = readJson(target / "manifest.json");
    verifyTree(target, manifest);
    if (manifest.at("request") != request) throw std::runtime_error("集計の入力または描画設定が一致しません。");
    std::cout << "再利用: " << target.string() << '\n';
    return;
  }
  const auto stage = lockDir / "summary";
  fs::create_directory(stage);
  try {
    report(stage, groups, training.schedule.matchesPerPlayer, opt);
    writeJson(stage / "manifest.json", {{"schema_version", kManifestVersion}, {"status", "success"},
      {"request", request}, {"experiment", common}, {"training", train}, {"files", hashTree(stage)}});
    if (pathExists(target)) throw std::runtime_error("集計の公開先がすでに存在します。");
    fs::rename(stage, target);
  } catch (...) {
    std::error_code ignored;
    fs::remove_all(stage, ignored);
    throw;
  }
  std::cout << "集計完了: " << target.string() << '\n';
}

}  // namespace project10::experiment
