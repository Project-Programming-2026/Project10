#include "experiment.hpp"
#include "experiment_metrics.hpp"
#include "integrated_build_info.hpp"
#include "project10/evaluation/experiment.hpp"
#include "project10/evaluation/reference.hpp"
#include "project10/io/csv.hpp"
#include "project10/io/process.hpp"
#include "project10/io/run_lock.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <memory>
#include <stdexcept>
#include <sstream>

namespace project10::experiment {
namespace {
using Clock = std::chrono::steady_clock;
constexpr const char* kHistory[] = {"players.csv", "matches.csv", "conditions.csv"};
constexpr const char* kCurves[] = {"probit", "logistic", "neural"};

class Workspace {
public:
  explicit Workspace(fs::path path) : path(std::move(path)) {
    if (!fs::create_directory(this->path)) throw std::runtime_error("一時領域がすでにあります。");
  }
  ~Workspace() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }
  const fs::path path;
};

void writeText(const fs::path& path, const std::string& text) {
  std::ofstream file(path, std::ios::binary);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file << text;
  file.close();
}

std::string utcNow() {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::ostringstream value;
  value.imbue(std::locale::classic());
  value << std::put_time(std::gmtime(&now), "%Y-%m-%dT%H:%M:%SZ");
  return value.str();
}

fs::path executable(const Options& opt, const std::string& name) {
  auto file = fs::absolute(opt.executable).parent_path() / name;
#ifdef _WIN32
  file += ".exe";
#endif
  return file;
}

fs::path lockPath(const fs::path& run) {
  return run.parent_path() / ("." + run.filename().string() + ".lock");
}

json historyHashes(const fs::path& run) {
  json hashes;
  for (auto file : kHistory) hashes[file] = hashFile(run / file);
  return hashes;
}

json generatedHashes(const fs::path& run) {
  auto hashes = historyHashes(run);
  for (auto file : {"config.json", "latent_parameters.csv", "ground_truth.csv",
                    "ground_truth_positive.csv", "ground_truth_negative.csv"})
    hashes[file] = hashFile(run / file);
  return hashes;
}

json identity(const Config& c) {
  return {{"run_id", c.condition.id}, {"cohort", c.condition.cohort}, {"role", c.condition.role},
    {"ability_seed", c.simulation.abilitySeed}, {"preset", c.preset}, {"base_run", c.base}};
}

fs::path generate(const Config& config, const Options& opt, const fs::path& workspace) {
  const auto id = config.condition.id;
  const auto name = io::runDirectoryName(id);
  const auto configDir = workspace / "configs" / name;
  fs::create_directories(configDir);
  writeText(configDir / "config.json", config.simulation.sourceText);
  const auto input = workspace / "stdin.txt";
  writeText(input, std::to_string(id) + "\n");
  io::runProcess(executable(opt, "project10").string(), {}, workspace, input);
  return workspace / runDirectory(id);
}

fs::path prepareWorker(const fs::path& root, const fs::path& source, const Config& config, bool usesSide) {
  const auto target = root / runDirectory(config.condition.id);
  fs::create_directories(target);
  const auto saved = json::parse(config.simulation.sourceText);
  json snapshot;
  for (auto key : {"run_id", "num_players", "matches_per_player", "rating_period_matches_per_player",
                   "evaluation_interval_matches_per_player", "files", "glicko", "advantage_elo"})
    snapshot[key] = saved.at(key);
  // 既存CLIの条件付きモードを有効にする。ラベルは先手有利幅とは無関係の固定値。
  if (usesSide) snapshot["comparison"] = {{"scenario", "S0"}};
  writeJson(target / "config.json", snapshot);
  for (auto file : kHistory) {
    if (!usesSide && std::string_view(file) == "conditions.csv") continue;
    fs::copy_file(source / file, target / file);
    if (hashFile(source / file) != hashFile(target / file))
      throw std::runtime_error("推定用入力のSHA-256が共通履歴と一致しません。");
  }
  return target;
}

void validateIndependent(const Config& reference, const Config& target) {
  const auto& t = target.simulation;
  const auto& r = reference.simulation;
  if (reference.condition.id != target.base || reference.base != target.base ||
      reference.preset != target.preset || reference.condition.cohort == target.condition.cohort ||
      std::string_view(reference.condition.role) != "training" || t.runID == r.runID ||
      t.abilitySeed == r.abilitySeed || t.matchingSeed == r.matchingSeed ||
      t.resultSeed == r.resultSeed || t.conditionSeed == r.conditionSeed ||
      t.winModel != r.winModel || t.numPlayers != r.numPlayers || t.matchesPerPlayer != r.matchesPerPlayer)
    throw std::runtime_error("学習用と評価用の集団、シード、生成設定を確認してください。");
}

struct FrozenModels {
  fs::path root;
  json training;
  json models = json::object();
};

FrozenModels freeze(const Config& train, const Options& opt, std::size_t curves,
                   bool requireSaved) {
  const auto directory = fs::absolute(runDirectory(train.condition.id));
  const auto lockDir = lockPath(directory);
  const io::RunLock lock(lockDir);
  const auto generator = executable(opt, "project10");
  const auto trainer = executable(opt, "project10_neuralskill");
  const auto manifest = directory / "training_manifest.json";
  json key{{"schema_version", kManifestVersion}, {"identity", identity(train)},
           {"generator_sha256", hashFile(generator)}, {"git_commit", PROJECT10_INTEGRATED_GIT_SHA}};
  if (pathExists(directory) && !fs::is_directory(fs::symlink_status(directory)))
    throw std::runtime_error("学習runには通常のディレクトリが必要です。");
  if (!pathExists(manifest)) {
    if (requireSaved) throw std::runtime_error("再利用に必要な学習manifestが見つかりません。");
    const Workspace generation(lockDir / "generation");
    const auto staged = generate(train, opt, generation.path);
    key["inputs"] = generatedHashes(staged);
    if (pathExists(directory)) {
      if (generatedHashes(directory) != key.at("inputs"))
        throw std::runtime_error("既存学習runの入力が、学習設定から生成した入力と一致しません。");
      writeJson(generation.path / "training_manifest.json", key);
      fs::create_hard_link(generation.path / "training_manifest.json", manifest);
    } else {
      writeJson(staged / "training_manifest.json", key);
      fs::rename(staged, directory);
    }
  } else {
    key["inputs"] = generatedHashes(directory);
    if (key != readJson(manifest) || key["inputs"]["config.json"] !=
        hashFile(fs::path("configs") / io::runDirectoryName(train.condition.id) / "config.json"))
      throw std::runtime_error("学習runの設定、生成器、入力SHA-256がmanifestと一致しません。");
  }

  const auto root = directory / "frozen_models";
  if (!requireSaved) fs::create_directory(root);
  if (!fs::is_directory(fs::symlink_status(root))) throw std::runtime_error("学習モデルの保存先が不正です。");
  FrozenModels result{root, key};
  for (std::size_t i = 0; i < curves; ++i) {
    const std::string curve = kCurves[i];
    const auto modelDir = root / curve;
    const auto filename = "neuralskill_" + curve + ".json";
    const json request{{"training", key}, {"curve", curve}, {"uses_side", true},
      {"trainer_sha256", hashFile(trainer)}};
    if (!pathExists(modelDir)) {
      if (requireSaved) throw std::runtime_error("保存済みモデルが見つかりません: " + curve);
      const auto started = Clock::now();
      const auto startedUtc = utcNow();
      const Workspace training(lockDir / "fit");
      const auto worker = prepareWorker(training.path, directory, train, true);
      for (auto name : kHistory)
        if (hashFile(worker / name) != key.at("inputs").at(name))
          throw std::runtime_error("学習用入力のSHA-256がmanifestと一致しません。");
      const auto input = training.path / "stdin.txt";
      writeText(input, std::to_string(train.condition.id) + "\n");
      std::cout << "学習: " << curve << std::endl;
      io::runProcess(trainer.string(), {"fit", curve, "--side"}, training.path, input);
      const auto artifact = training.path / "model";
      fs::create_directory(artifact);
      fs::rename(worker / filename, artifact / filename);
      const auto model = readJson(artifact / filename);
      if (model.at("curve") != curve || model.at("training_run") != train.condition.id ||
          model.at("uses_side") != true || model.at("version") != 1)
        throw std::runtime_error("学習モデルのメタデータが一致しません。");
      writeJson(artifact / "manifest.json", {{"schema_version", kManifestVersion}, {"status", "success"},
        {"request", request}, {"files", hashTree(artifact)}, {"backend", model.at("training_backend")},
        {"started_utc", startedUtc}, {"elapsed_seconds", std::chrono::duration<double>(Clock::now() - started).count()}});
      fs::rename(artifact, modelDir);
    }
    const auto saved = readJson(modelDir / "manifest.json");
    verifyTree(modelDir, saved);
    if (saved.at("request") != request)
      throw std::runtime_error("学習モデルの由来または学習器が一致しません: " + curve);
    result.models[curve] = saved;
  }
  return result;
}

struct Method {
  std::string key, program, predictions, online, profile, curve;
  std::vector<std::string> arguments;
  bool usesSide = false;
  bool compatibility = false;
  Clock::time_point started{};
};

std::vector<Method> methodsFor(const Config& config, bool all, const fs::path& modelRoot) {
  const auto id = config.condition.id;
  std::vector<Method> methods;
  if (all) {
    for (const auto& key : io::ratingMethods(true, true)) {
      const auto c = io::loadRatingConfig(id, key, "configs");
      const bool side = key == "AdvantageElo";
      const bool direct = key != "Glicko" && key != "TrueSkill";
      methods.push_back({key, direct ? "project10_predict" : key == "Glicko" ? "project10_glicko" : "project10_trueskill",
        c.predictionsFile, side ? "online_predictions.csv" : "", {}, {},
        direct ? std::vector<std::string>{std::to_string(id), key} : std::vector<std::string>{}, side});
    }
  }
  methods.push_back({"TrueSkillSide", "project10_trueskill", "predictions.csv", "online.csv",
                     {}, {}, {"--side-advantage"}, true});
  const auto modelPath = [&](const std::string& curve) {
    return (modelRoot / curve / ("neuralskill_" + curve + ".json")).string();
  };
  const auto neural = [&](const std::string& key) {
    const std::string curve(io::neuralSkillCurve(key));
    methods.push_back({key, "project10_neuralskill", "neuralskill_" + curve + ".csv",
      "neuralskill_" + curve + "_online.csv", {}, curve, {"predict", modelPath(curve), "--online"}, true});
  };
  neural(kBaselineMethod);
  if (all) {
    neural("NeuralSkillLogistic");
    neural("RankNet");
  }
  const auto integrated = [&](const std::string& profile) {
    const bool cold = profile == "cold" || profile == "cold-compat";
    const bool compat = profile == "cold-compat" || profile == "reference-compat";
    Method m{"Integrated-" + profile, "project10_integrated", "predictions.csv", "online.csv", profile,
      cold ? "" : "probit", {"predict", profile}, profile != "hidden", compat};
    if (!cold) m.arguments.push_back(modelPath("probit"));
    methods.push_back(std::move(m));
  };
  for (auto profile : {"fixed", "adaptive", "zero-start"}) integrated(profile);
  if (all) for (auto profile : {"cold", "hidden", "reference-compat", "cold-compat"}) integrated(profile);
  return methods;
}

void snapshotModels(const FrozenModels& models, const fs::path& root) {
  fs::create_directory(root);
  for (const auto& [curve, saved] : models.models.items()) {
    const auto dest = root / curve;
    fs::copy(models.root / curve, dest, fs::copy_options::recursive);
    verifyTree(dest, saved);
  }
}

json evaluate(const Method& method, const Config& config, const fs::path& directory,
              const evaluation::ExperimentEvaluator& evaluator, const std::vector<Match>& matches) {
  const auto prediction = directory / "predictions.csv";
  if (io::hasConditionalPredictions(prediction.string()) != method.usesSide)
    throw std::runtime_error("予測CSVの先後形式が手法の設定と一致しません: " + method.key);
  const auto results = evaluator.score(prediction, method.usesSide);
  const int id = config.condition.id;
  io::writeMseCsv((directory / "conditional_mse.csv").string(), id, results.conditionalMse);
  io::writeMseCsv((directory / "mean_mse.csv").string(), id, results.meanMse);
  io::writeRankingCsv((directory / "ranking.csv").string(), id, results.ranking);
  const auto roundSize = static_cast<std::uint64_t>(config.schedule.numPlayers / 2);
  const auto checkpoint = static_cast<std::uint64_t>(config.schedule.interval);
  std::vector<evaluation::ForecastMetrics> online;
  if (method.key == "AdvantageElo") {
    const auto scores = evaluation::calculateOnlineMetrics((directory / "online.csv").string(),
      id, matches, config.schedule.numPlayers, config.schedule.interval);
    io::writeOnlineMetricsCsv((directory / "elo_advantage_online_metrics.csv").string(), id, scores);
    for (const auto& row : scores) online.push_back({row.matchesPerPlayer, row.advantageLogLoss, row.advantageBrier});
  } else if (!method.online.empty()) {
    online = evaluation::calculateForecastMetrics((directory / "online.csv").string(), id, matches,
      config.schedule.numPlayers, config.schedule.interval, method.usesSide);
  }

  json points = json::array();
  for (std::size_t i = 0; i < results.ranking.size(); ++i) {
    const auto& rank = results.ranking[i];
    const auto rounds = (i + 1) * checkpoint;
    json point{{"matches_per_player", rounds}, {"conditional_mse", results.conditionalMse[i].mse},
      {"mean_mse", results.meanMse[i].mse}, {"kendall", rank.kendallDistance},
      {"weighted_kendall", rank.weightedKendallDistance},
      {"normalized_weighted_kendall", rank.normalizedWeightedKendallDistance
        ? json(*rank.normalizedWeightedKendallDistance) : json(nullptr)},
      {"log_loss", online.empty() ? json(nullptr) : json(online.at(i).logLoss)},
      {"brier", online.empty() ? json(nullptr) : json(online.at(i).brier)}};
    points.push_back(point);
  }
  const auto players = roundSize * 2;
  return {{"uses_side", method.usesSide}, {"compatibility_only", method.compatibility},
    {"training_model", method.curve.empty() ? json(nullptr) : json(method.curve)},
    {"online", method.online.empty() ? "unsupported" : "recorded_before_observe"},
    {"prediction_rows", players * (players - 1) / 2 * results.ranking.size() * (method.usesSide ? 2 : 1)},
    {"online_rows", method.online.empty() ? 0 : matches.size()}, {"metrics", points}};
}

void writeMetricTable(const fs::path& directory, const json& points) {
  std::ofstream table(directory / "metrics.csv", std::ios::binary);
  table.exceptions(std::ios::failbit | std::ios::badbit);
  table.imbue(std::locale::classic());
  table << std::setprecision(std::numeric_limits<double>::max_digits10) << "matches_per_player";
  for (const auto& m : kMetrics) table << ',' << m.key;
  table << '\n';
  for (const auto& point : points) {
    table << point.at("matches_per_player").get<int>();
    for (const auto& m : kMetrics) {
      table << ',';
      if (point.at(m.key).is_null()) table << "NA";
      else table << point.at(m.key).get<double>();
    }
    table << '\n';
  }
  table.close();
}

void addEloOnline(json& outputs, const fs::path& run, const Config& config,
                  const std::vector<Match>& matches) {
  auto& elo = outputs.at("Elo");
  const auto scores = evaluation::calculateOnlineMetrics(
    (run / "methods/AdvantageElo/online.csv").string(), config.condition.id,
    matches, config.schedule.numPlayers, config.schedule.interval);
  elo["online"] = "recorded_before_observe_in_AdvantageElo";
  elo["online_rows"] = matches.size();
  for (std::size_t i = 0; i < scores.size(); ++i) {
    elo["metrics"][i]["log_loss"] = scores[i].eloLogLoss;
    elo["metrics"][i]["brier"] = scores[i].eloBrier;
  }
  // この出力の列で、同じ履歴に対するEloとAdvantage-Eloの試合前スコアを照合できる。
  fs::copy_file(run / "methods/AdvantageElo/elo_advantage_online_metrics.csv", run / "methods/Elo/online_metrics.csv");
}

std::vector<std::vector<double>> readTrace(const fs::path& path, std::size_t columns) {
  std::ifstream file(path);
  std::string line;
  if (!std::getline(file, line)) throw std::runtime_error("診断CSVを読み込めません: " + path.string());
  std::vector<std::vector<double>> rows;
  while (std::getline(file, line)) {
    std::replace(line.begin(), line.end(), ',', ' ');
    std::istringstream input(line);
    input.imbue(std::locale::classic());
    std::vector<double> row(columns);
    for (auto& value : row)
      if (!(input >> value) || !std::isfinite(value)) throw std::runtime_error("診断CSVの値が不正です。");
    if (!(input >> std::ws).eof()) throw std::runtime_error("診断CSVの列数が不正です。");
    rows.push_back(std::move(row));
  }
  if (file.bad() || rows.empty()) throw std::runtime_error("診断CSVのデータがありません: " + path.string());
  return rows;
}

void appendDiagnostics(const fs::path& run, const Config& config, const json& outputs,
                       std::vector<evaluation::MetricPlot>& plots) {
  const auto roundSize = config.schedule.numPlayers / 2;
  evaluation::MetricPlot side{"side_mean", "Side effect (normalized rating units)", {}};
  for (const auto& [method, data] : outputs.items()) {
    if (data.at("compatibility_only") == true) continue;
    const auto dir = run / "methods" / method;
    const bool trueSkill = method == "TrueSkillSide";
    const auto trace = dir / (trueSkill ? "side_effect.csv" : "side.csv");
    if (!pathExists(trace)) continue;
    evaluation::MetricSeries series{method, {}};
    const double unit = trueSkill ? std::sqrt(2.0) * (25.0 / 6.0) : 1.0;
    for (const auto& row : readTrace(trace, trueSkill ? 5 : 4))
      series.points.push_back({static_cast<int>(row[1]) / roundSize, row[2] / unit});
    side.series.push_back(std::move(series));
  }
  if (!side.series.empty()) plots.push_back(std::move(side));

  const auto diagnostics = run / "diagnostics.csv";
  if (!pathExists(diagnostics)) return;
  const auto rows = readTrace(diagnostics, 6);
  constexpr MetricDefinition columns[] = {{"components", "Connected components"},
    {"max_component", "Players in largest component"}, {"unique_opponents", "Mean distinct opponents"},
    {"repeat_rate", "Rematch rate"}, {"side_imbalance", "Mean absolute side-count difference"}};
  for (std::size_t i = 0; i < std::size(columns); ++i) {
    auto plot = metricPlot(columns[i]);
    evaluation::MetricSeries series{config.simulation.skillMatching ? "glicko2_skill" : "uniform_random", {}};
    for (const auto& row : rows) series.points.push_back({static_cast<int>(row[0]), row[i + 1]});
    plot.series.push_back(std::move(series));
    plots.push_back(std::move(plot));
  }
}

void plotRun(const fs::path& run, const Options& opt, const Config& config, const json& outputs, double floor) {
  std::vector<evaluation::MetricPlot> plots;
  for (const auto& metric : kMetrics) {
    auto plot = metricPlot(metric);
    for (const auto& [algorithm, output] : outputs.items()) {
      if (output.at("compatibility_only") == true) continue;
      evaluation::MetricSeries series{algorithm, {}};
      for (const auto& point : output.at("metrics")) {
        const auto& value = point.at(metric.key);
        series.points.push_back({point.at("matches_per_player").get<int>(),
          value.is_null() ? std::optional<double>{} : value.get<double>()});
      }
      plot.series.push_back(std::move(series));
    }
    if (std::string_view(metric.key) == "conditional_mse") {
      evaluation::MetricSeries lowerBound{"Side-blind theoretical floor", {}};
      for (int round = config.schedule.interval; round <= config.schedule.matchesPerPlayer; round += config.schedule.interval)
        lowerBound.points.push_back({round, floor});
      plot.series.push_back(std::move(lowerBound));
    }
    plots.push_back(std::move(plot));
  }
  appendDiagnostics(run, config, outputs, plots);
  evaluation::plotMetrics(run / opt.name, io::runDirectoryName(config.condition.id) + " (" +
    config.simulation.scenario + ")", plots, opt.png, opt.gnuplot);
}

}  // namespace

void run(int id, const std::string& mode, const Options& opt) {
  if (mode != "train" && mode != "all" && mode != "p0")
    throw std::invalid_argument("--experimentはtrain、all、p0から選択してください。");
#ifndef PROJECT10_RUN_HAS_INTEGRATED
  if (mode != "train")
    throw std::runtime_error("比較にはPROJECT10_ENABLE_INTEGRATED=ONでのビルドが必要です。");
#endif
  if (!PROJECT10_INTEGRATED_GIT_SHA) throw std::runtime_error("Gitチェックアウトでビルドしてください。");
  const auto started = Clock::now();
  const auto startedUtc = utcNow();
  validateName(opt.name);
  const auto config = load(id);
  if ((mode == "train") != (config.condition.cohort == 0))
    throw std::runtime_error("trainには学習run、allまたはp0には開発・評価runを指定してください。");
  fs::create_directories("runs");
  if (!fs::is_directory(fs::symlink_status("runs")))
    throw std::runtime_error("runsには通常のディレクトリが必要です。");
  if (mode == "train") {
    freeze(config, opt, 3, opt.reuse);
    return;
  }
  const auto target = fs::absolute(runDirectory(id));
  const auto targetLock = lockPath(target);
  const io::RunLock lock(targetLock);
  const bool saved = pathExists(target);
  if (saved && !opt.reuse)
    throw std::runtime_error("既存runを上書きできません。--reuse-existingで検証済みの結果を再利用してください。");
  const auto training = load(config.base);
  validateIndependent(training, config);
  const auto frozen = freeze(training, opt, mode == "all" ? 3 : 1, saved);
  const Workspace stage(targetLock / "experiment");
  const auto modelRoot = stage.path / "models";
  const auto methods = methodsFor(config, mode == "all", modelRoot);
  json build{{"git_commit", PROJECT10_INTEGRATED_GIT_SHA}, {"git_dirty", PROJECT10_INTEGRATED_GIT_DIRTY},
    {"compiler", PROJECT10_EXPERIMENT_COMPILER}, {"configuration", PROJECT10_EXPERIMENT_CONFIGURATION},
    {"system", PROJECT10_EXPERIMENT_SYSTEM}};
  for (const auto& method : methods) build["binaries"][method.program] = hashFile(executable(opt, method.program));
  for (auto name : {"project10", "project10_run"}) build["binaries"][name] = hashFile(executable(opt, name));
#ifdef PROJECT10_RUN_HAS_MATCHING_DIAGNOSTICS
  build["binaries"]["project10_matching_diagnostics"] = hashFile(executable(opt, "project10_matching_diagnostics"));
#endif
  const json render{{"name", opt.name}, {"png", opt.png}, {"gnuplot", opt.gnuplot}};
  if (saved) {
    const auto manifest = readJson(target / "manifest.json");
    verifyTree(target, manifest);
    if (manifest.at("producer") != "project10_run --experiment" || manifest.at("identity") != identity(config) ||
        manifest.at("mode") != mode || manifest.at("build") != build || manifest.at("render") != render ||
        manifest.at("training") != frozen.training || manifest.at("models") != frozen.models ||
        manifest.at("inputs").at("config.json") != hashFile(fs::path("configs") / target.filename() / "config.json"))
      throw std::runtime_error("再利用には保存済みrunと同じ設定、ビルド、モデル、描画指定が必要です。");
    std::cout << "再利用: " << target.string() << '\n';
    return;
  }

  snapshotModels(frozen, modelRoot);
  const auto run = generate(config, opt, stage.path);
  const auto hashes = generatedHashes(run);
  if (hashes.at("matches.csv") == frozen.training.at("inputs").at("matches.csv") ||
      hashes.at("latent_parameters.csv") == frozen.training.at("inputs").at("latent_parameters.csv"))
    throw std::runtime_error("学習runと評価runの対戦履歴または潜在能力が同一です。");
  fs::rename(modelRoot, run / "models");
  // 推定中に使うモデルパスはworkerとは別の、当該run内の検証済みコピー。
  auto work = methodsFor(config, mode == "all", run / "models");
  auto matches = io::readMatchesCsv((run / "matches.csv").string(), config.schedule.numPlayers,
    config.schedule.matchesPerPlayer, config.schedule.period);
  io::readConditionsCsv((run / "conditions.csv").string(), matches);
  evaluation::ExperimentEvaluator evaluator(run, id, config.schedule.numPlayers,
    config.schedule.matchesPerPlayer, config.schedule.interval);
  json reference;
  if (mode == "all") {
    const auto data = evaluation::captureFixedReference(config.simulation);
    fs::create_directory(run / "ranked_reference");
    writeText(run / "ranked_reference/config.json", data.config);
    writeText(run / "ranked_reference/glicko2_rating.csv", data.ratings);
    fs::copy_file("samples/glicko_baseline/README.md", run / "ranked_reference/README.md");
    reference = {{"source", "samples/glicko_baseline"}, {"source_pr", 28},
                 {"files", hashTree(run / "ranked_reference")}};
  }
#ifdef PROJECT10_RUN_HAS_MATCHING_DIAGNOSTICS
  io::runProcess(executable(opt, "project10_matching_diagnostics").string(), {}, stage.path, stage.path / "stdin.txt");
#endif

  fs::create_directory(run / "methods");
  json outputs;
  for (std::size_t first = 0; first < work.size();) {
    const Workspace batch(stage.path / "workers");
    std::vector<std::unique_ptr<io::ChildProcess>> children;
    const auto count = std::min(opt.jobs, work.size() - first);
    for (std::size_t i = 0; i < count; ++i) {
      auto& method = work[first + i];
      const auto worker = batch.path / method.key;
      prepareWorker(worker, run, config, method.usesSide);
      if (method.key == "rankedGlicko2") {
        fs::create_directory(worker / "samples");
        fs::copy(run / "ranked_reference", worker / "samples/glicko_baseline", fs::copy_options::recursive);
      }
      method.started = Clock::now();
      std::cout << "予測: " << method.key << std::endl;
      children.push_back(std::make_unique<io::ChildProcess>(executable(opt, method.program).string(),
        method.arguments, worker, stage.path / "stdin.txt"));
    }
    for (std::size_t i = 0; i < count; ++i) {
      const auto& method = work[first + i];
      children[i]->wait();
      const auto seconds = std::chrono::duration<double>(Clock::now() - method.started).count();
      const auto workerRun = batch.path / method.key / runDirectory(id);
      const auto destination = run / "methods" / method.key;
      auto methodInputs = historyHashes(run);
      if (!method.usesSide) methodInputs.erase("conditions.csv");
      for (const auto& [file, hash] : methodInputs.items()) {
        if (hashFile(workerRun / file) != hash)
          throw std::runtime_error("推定後の入力SHA-256が共通履歴と一致しません: " + method.key);
      }
      if (!method.profile.empty()) {
        const auto produced = workerRun / ("integrated_" + method.profile);
        const auto ownManifest = readJson(produced / "manifest.json");
        if (ownManifest.contains("test_fake") || ownManifest.at("status") != "success" ||
            ownManifest.at("profile") != method.profile ||
            ownManifest.at("git_commit") != PROJECT10_INTEGRATED_GIT_SHA)
          throw std::runtime_error("統合レーティング本番CLIのmanifestを確認できません。");
        for (const auto& input : ownManifest.at("inputs")) {
          const auto file = fs::path(input.at("path").get<std::string>()).filename().string();
          if (methodInputs.contains(file) && methodInputs.at(file) != input.at("sha256"))
            throw std::runtime_error("統合レーティングの入力SHA-256が一致しません。");
          if (!method.curve.empty() && file == "neuralskill_probit.json" &&
              frozen.models.at(method.curve).at("files").at(file) != input.at("sha256"))
            throw std::runtime_error("統合レーティングのモデルSHA-256が一致しません。");
        }
        fs::rename(produced, destination);
      } else if (method.key == "TrueSkillSide") {
        fs::rename(workerRun / "trueskill_side", destination);
      } else {
        fs::create_directory(destination);
        fs::rename(workerRun / method.predictions, destination / "predictions.csv");
        if (!method.online.empty()) fs::rename(workerRun / method.online, destination / "online.csv");
        if (method.key == "Glicko2") fs::rename(workerRun / "glicko2_rating.csv", destination / "glicko2_rating.csv");
      }
      fs::copy_file(workerRun / "config.json", destination / "rating_config.json");
      methodInputs["rating_config.json"] = hashFile(destination / "rating_config.json");
      if (method.compatibility) {
        // 互換確認用の出力は、通常の比較や集計の手法数に含めない。
        if (method.profile == "reference-compat")
          std::cout << "互換プロファイル: #54 pair/probit\n";
        else std::cout << "互換プロファイル: #53相当の遷移分散\n";
      }
      outputs[method.key] = evaluate(method, config, destination, evaluator, matches);
      outputs[method.key]["inputs"] = methodInputs;
      outputs[method.key]["seconds_until_prediction_collected"] = seconds;
    }
    first += count;
  }
  if (mode == "all") addEloOnline(outputs, run, config, matches);
  for (const auto& [method, data] : outputs.items())
    writeMetricTable(run / "methods" / method, data.at("metrics"));
  plotRun(run, opt, config, outputs, evaluator.hiddenMseFloor());

  const bool missingKendall = outputs.begin().value().at("metrics").at(0).at("normalized_weighted_kendall").is_null();
  const json manifest{{"schema_version", kManifestVersion}, {"producer", "project10_run --experiment"},
    {"status", "success"}, {"identity", identity(config)}, {"config", json::parse(config.simulation.sourceText)},
    {"mode", mode}, {"build", build}, {"render", render}, {"jobs", opt.jobs}, {"inputs", hashes},
    {"training", frozen.training}, {"models", frozen.models}, {"ranked_reference", reference}, {"methods", outputs},
    {"hidden_mse_floor", evaluator.hiddenMseFloor()},
    {"missing_normalized_kendall", missingKendall ? json("all_latent_abilities_equal") : json(nullptr)},
    {"diagnostics", pathExists(run / "diagnostics.csv") ? "diagnostics.csv" : "disabled_at_build"},
    {"files", hashTree(run)}, {"started_utc", startedUtc}, {"elapsed_seconds", std::chrono::duration<double>(Clock::now() - started).count()}};
  writeJson(run / "manifest.json", manifest);
  if (pathExists(target)) throw std::runtime_error("結果の公開先がすでに存在します。");
  fs::rename(run, target);
  std::cout << "実験完了: " << target.string() << '\n';
}

}  // namespace project10::experiment
