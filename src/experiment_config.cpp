#include "experiment.hpp"
#include "project10/io/run_lock.hpp"
#include "project10/io/sha256.hpp"

#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace project10::experiment {
namespace {

std::uint64_t seed(const std::string& preset, int cohort, int stream) {
  const int offset = preset == "smoke" ? 10000 : preset == "pilot" ? 20000 : 0;
  return 2026120400ULL + offset + 10 * cohort + stream;
}

json settings(const std::string& preset, int base, const Condition& c, const simulation::WinProbabilityModel& model) {
  const bool smoke = preset == "smoke";
  const std::map<std::string, std::string> stems{
    {"Elo", "elo"}, {"Glicko", "glicko"}, {"Glicko2", "glicko2"}, {"TrueSkill", "trueskill"},
    {"AdvantageElo", "advantage_elo"}, {"rankedGlicko2", "ranked_glicko2"}
  };
  json files{{"players", "players.csv"}, {"matches", "matches.csv"},
    {"latent_parameters", "latent_parameters.csv"}, {"ground_truth", "ground_truth.csv"}};
  for (const auto& [method, stem] : stems) {
    files["predictions"][method] = stem + ".csv";
    files["mse"][method] = stem + "_mse.csv";
  }
  json config{{"schema_version", "1.0"}, {"run_id", c.id}, {"num_players", smoke ? 8 : 100},
    {"matches_per_player", smoke ? 20 : 200}, {"rating_period_matches_per_player", 10},
    {"evaluation_interval_matches_per_player", 10},
    {"ability_distribution", {{"type", "normal"}, {"mean", 0}, {"std", 1}}},
    {"matchmaking", c.skill ? "glicko2_skill" : "uniform_random"},
    {"seeds", {{"ability", seed(preset, c.cohort, 1)}, {"matching", seed(preset, c.cohort, 2)},
                {"result", seed(preset, c.cohort, 3)}}},
    {"comparison", {{"scenario", c.side ? "S1" : "S0"}, {"side_advantage", c.side},
                    {"condition_seed", seed(preset, c.cohort, 4)}}},
    {"glicko", {{"initial_rating", 1500}, {"initial_rd", 350}, {"rd_growth", 0}}},
    {"advantage_elo", {{"initial_advantage", 0}, {"k_advantage", 1}}},
    {"experiment", {{"preset", preset}, {"base_run", base}, {"cohort", c.cohort}, {"role", c.role}}},
    {"files", std::move(files)}};
  if (const auto* logistic = std::get_if<simulation::LogisticModel>(&model)) {
    config["model"] = "logistic_1d";
    config["logistic_scale"] = logistic->scale;
  } else {
    config["model"] = "probit_1d";
    config["performance_std"] = std::get<simulation::ProbitModel>(model).performanceStd;
  }
  if (c.cohort != 0) config["neuralskill_training_run"] = base;
  return config;
}

void regularDirectory(const fs::path& directory) {
  if (!fs::is_directory(fs::symlink_status(directory)))
    throw std::runtime_error("通常のディレクトリが必要です: " + directory.string());
}

}  // namespace

fs::path runDirectory(int id) { return fs::path("runs") / io::runDirectoryName(id); }

bool pathExists(const fs::path& path) { return fs::exists(fs::symlink_status(path)); }

void validateName(const std::string& name) {
  if (name.empty() || name.size() > 64 ||
      name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
    throw std::invalid_argument("--nameは英数字、ハイフン、アンダースコアの1〜64文字で指定してください。");
}

std::string hashFile(const fs::path& path) {
  if (!fs::is_regular_file(fs::symlink_status(path)))
    throw std::runtime_error("通常ファイルが必要です: " + path.string());
  return io::sha256File(path);
}

json readJson(const fs::path& path) {
  if (!fs::is_regular_file(fs::symlink_status(path)))
    throw std::runtime_error("JSONが見つかりません: " + path.string());
  std::ifstream file(path, std::ios::binary);
  auto value = json::parse(file);
  if (file.bad()) throw std::runtime_error("JSONを読み込めません: " + path.string());
  return value;
}

void writeJson(const fs::path& path, const json& value) {
  std::ofstream file(path, std::ios::binary);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file << value.dump(2) << '\n';
  file.close();
}

json hashTree(const fs::path& root, const fs::path& excluded) {
  regularDirectory(root);
  json files = json::object();
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    const auto relative = entry.path().lexically_relative(root);
    if (relative == excluded || fs::is_directory(entry.symlink_status())) continue;
    files[relative.generic_string()] = hashFile(entry.path());
  }
  return files;
}

void verifyTree(const fs::path& root, const json& manifest) {
  if (manifest.at("schema_version") != kManifestVersion || manifest.at("status") != "success" ||
      manifest.at("files") != hashTree(root, "manifest.json"))
    throw std::runtime_error("manifestと保存済みファイルのSHA-256が一致しません: " + root.string());
}

std::vector<Condition> plan(const std::string& preset, int base) {
  if (base < 0 || base > std::numeric_limits<int>::max() - 21)
    throw std::invalid_argument("実験の開始run IDが範囲外です。");
  std::vector<Condition> runs{{base, 0, "training", 1, false}, {base + 1, 1, "development", 1, false}};
  if (preset == "smoke" || preset == "pilot") {
    runs.push_back({base + 2, 11, "evaluation", 0, false});
    runs.push_back({base + 3, 11, "evaluation", 1, false});
    runs.push_back({base + 4, 11, "evaluation", 0, true});
    runs.push_back({base + 5, 11, "evaluation", 1, true});
  } else if (preset == "formal") {
    for (int cohort = 11; cohort <= 15; ++cohort)
      for (int side : {0, 1})
        for (bool skill : {false, true})
          runs.push_back({base + static_cast<int>(runs.size()), cohort, "evaluation", side, skill});
  } else {
    throw std::invalid_argument("実験設定の種類はsmoke、pilot、formalから選択してください。");
  }
  return runs;
}

void prepare(const std::string& preset, int base, const simulation::WinProbabilityModel& model) {
  const auto runs = plan(preset, base);
  const auto* logistic = std::get_if<simulation::LogisticModel>(&model);
  const double scale = logistic ? logistic->scale : std::get<simulation::ProbitModel>(model).performanceStd;
  if (!(scale > 0) || !std::isfinite(scale))
    throw std::invalid_argument("勝率生成モデルの尺度には正の有限値が必要です。");
  fs::create_directories("configs");
  regularDirectory("configs");
  const fs::path lockPath = "configs/.experiment-configs.lock";
  const io::RunLock lock(lockPath);
  // あらかじめ全IDの衝突を検出し、設定を書き出す前に停止する。
  for (const auto& c : runs) {
    if (pathExists(fs::path("configs") / io::runDirectoryName(c.id)) || pathExists(runDirectory(c.id)))
      throw std::runtime_error("設定または結果がすでに存在します: " + io::runDirectoryName(c.id));
  }
  std::vector<fs::path> staged;
  try {
    for (const auto& c : runs) {
      const auto dir = lockPath / io::runDirectoryName(c.id);
      fs::create_directory(dir);
      staged.push_back(dir);
      writeJson(dir / "config.json", settings(preset, base, c, model));
      io::loadConfig(c.id, lockPath);
    }
    for (const auto& dir : staged) fs::rename(dir, fs::path("configs") / dir.filename());
  } catch (...) {
    for (const auto& dir : staged) {
      std::error_code ignored;
      fs::remove_all(dir, ignored);
    }
    throw;
  }
}

Config load(int id) {
  auto sim = io::loadConfig(id);
  const auto saved = json::parse(sim.sourceText);
  const auto& meta = saved.at("experiment");
  const auto preset = meta.at("preset").get<std::string>();
  const int base = meta.at("base_run").get<int>();
  for (const auto& c : plan(preset, base)) {
    if (c.id != id) continue;
    if (saved != settings(preset, base, c, sim.winModel))
      throw std::runtime_error("保存された実験設定がプリセットと一致しません: " + io::runDirectoryName(id));
    const auto schedule = io::loadRatingConfig(id, "TrueSkill", "configs");
    return {std::move(sim), schedule, base, preset, c};
  }
  throw std::runtime_error("run IDが実験設定の範囲外です。");
}

}  // namespace project10::experiment
