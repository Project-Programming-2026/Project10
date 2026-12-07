#include "project10/io/config.hpp"
#include "project10/io/csv.hpp"
#include "project10/io/sha256.hpp"
#include "project10/io/rating_cli.hpp"
#include "project10/ratings/integrated.hpp"
#include "neuralskill_model_io.hpp"
#include "integrated_build_info.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace io = project10::io;
using namespace project10::ratings;
using nlohmann::json;
using Clock = std::chrono::steady_clock;
constexpr auto usage = "使い方: project10_integrated predict <reference-compat|fixed|adaptive|zero-start|cold|cold-compat|hidden> [model.json]";

RatingConfig profileConfig(std::string_view profile, int runID, const json& saved) {
  RatingConfig cfg;
  if (profile == "hidden") cfg.mode = SideMode::Hidden;
  if (profile == "fixed" || profile == "reference-compat") cfg.mode = SideMode::Fixed;
  if (cfg.mode != SideMode::Adaptive) cfg.initial_side_variance = 0.0;
  if (profile == "reference-compat" || profile == "cold-compat") cfg.player_drift_variance = 0.0002;
  if (saved.is_null()) return cfg;

  using io::neuralskill::readModelInteger;
  if (readModelInteger(saved, "version") != 1 || readModelInteger(saved, "training_run") == runID)
    throw std::invalid_argument("版1のモデルを使用し、学習runと評価runを分けてください。");
  if (saved.contains("weights") || (saved.contains("algorithm") && saved.at("algorithm") != "neuralskill") ||
      saved.at("curve") != "probit" || saved.at("bend") != 0.0 || saved.at("uses_side") != true ||
      std::abs(saved.at("side").get<double>()) > 3.0)
    throw std::invalid_argument("fit probit --sideで学習したプロビットモデルが必要です。");
  cfg.slope = saved.at("slope").get<double>();
  if (cfg.slope < 0.2 || cfg.slope > 4.0) throw std::invalid_argument("モデルの傾きが範囲外です。");
  if (profile != "hidden" && profile != "zero-start") cfg.initial_side_mean = saved.at("side").get<double>();
  return cfg;
}

class StagedRun {
public:
  explicit StagedRun(const fs::path& lock) : path(lock / "integrated") {
    if (!fs::create_directory(path)) throw std::runtime_error("一時ディレクトリがすでにあります。");
  }
  ~StagedRun() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }
  const fs::path path;
};

std::ofstream csv(const fs::path& path, const char* header) {
  std::ofstream file(path);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file.imbue(std::locale::classic());
  file << std::setprecision(std::numeric_limits<double>::max_digits10) << header << '\n';
  return file;
}

Forecast checkedForecast(const IntegratedRating& rating, const Fixture& fixture) {
  const auto p = rating.predict(fixture);
  validateForecast(p);
  return p;
}

json replay(const fs::path& dir, int runID, const io::RatingConfig& run,
            const RatingConfig& config, const std::vector<Match>& matches) {
  const bool hidden = config.mode == SideMode::Hidden;
  auto predictions = csv(dir / "predictions.csv", hidden
    ? "run_id,matches_per_player,player_a,player_b,predicted_p_a_wins"
    : "run_id,matches_per_player,player_a,player_b,z,predicted_p_a_wins");
  auto online = csv(dir / "online.csv", "run_id,match_id,player_a,player_b,z,p_a,log_p_a,log_p_b");
  auto side = csv(dir / "side.csv", "run_id,matches_seen,mean,variance");
  auto marginals = csv(dir / "marginals.csv", "run_id,matches_per_player,player_id,mean,variance");

  IntegratedRating rating(run.numPlayers, config);
  std::vector<bool> played(run.numPlayers);
  const auto roundSize = static_cast<std::uint64_t>(run.numPlayers / 2);
  std::uint64_t predictionRows = 0, sideRows = 0, marginalRows = 0;
  for (const auto& m : matches) {
    const auto seen = m.matchID + 1;
    try {
      if (played[m.playerA] || played[m.playerB]) throw std::invalid_argument("同一ラウンドに出場が重複しています。");
      played[m.playerA] = played[m.playerB] = true;
      const Fixture fixture{m.playerA, m.playerB, hidden ? 0 : m.condition};
      const auto p = checkedForecast(rating, fixture);
      online << runID << ',' << m.matchID << ',' << fixture.player_a << ',' << fixture.player_b << ','
             << fixture.z << ',' << p.p_a << ',' << p.log_p_a << ',' << p.log_p_b << '\n';
      rating.observe(fixture, m.resultA);

      if (seen % roundSize != 0) continue;
      std::fill(played.begin(), played.end(), false);
      const auto rounds = seen / roundSize;
      if (rounds % run.interval != 0) continue;
      const auto h = rating.side();
      const bool fixedMean = config.mode == SideMode::Hidden || config.mode == SideMode::Fixed;
      if (!std::isfinite(h.mean) || !std::isfinite(h.variance) ||
          (config.mode == SideMode::Adaptive ? h.variance <= 0.0 : h.variance != 0.0) ||
          (fixedMean && h.mean != config.initial_side_mean))
        throw std::domain_error("先手効果の平均または分散が不正です。");
      side << runID << ',' << seen << ',' << h.mean << ',' << h.variance << '\n';
      ++sideRows;
      // 別の集団の初期分散を決める参照分布として、この時点の全選手の推定周辺分布を残す。
      for (int id = 0; id < run.numPlayers; ++id) {
        const auto x = rating.player(id);
        if (!std::isfinite(x.mean) || !std::isfinite(x.variance) || x.variance <= 0.0)
          throw std::domain_error("選手の平均または分散が不正です。");
        marginals << runID << ',' << rounds << ',' << id << ',' << x.mean << ',' << x.variance << '\n';
        ++marginalRows;
      }
      for (int a = 0; a < run.numPlayers; ++a) {
        for (int b = a + 1; b < run.numPlayers; ++b) {
          for (int z : {hidden ? 0 : 1, -1}) {
            const auto forecast = checkedForecast(rating, {a, b, z});
            predictions << runID << ',' << rounds << ',' << a << ',' << b << ',';
            if (!hidden) predictions << z << ',';
            predictions << forecast.p_a << '\n';
            ++predictionRows;
            if (hidden) break;
          }
        }
      }
    } catch (const std::exception& error) {
      throw std::runtime_error("match_id=" + std::to_string(m.matchID) + " " + error.what());
    }
  }
  predictions.close();
  online.close();
  side.close();
  marginals.close();
  return {{"predictions.csv", predictionRows}, {"online.csv", matches.size()}, {"side.csv", sideRows},
          {"marginals.csv", marginalRows}};
}

// ロック中のrun入力と、ロック下へコピーした学習モデルのハッシュを記録する。
json inputHash(const fs::path& path, const fs::path& source) {
  return {{"path", fs::absolute(path).lexically_normal().string()}, {"sha256", io::sha256File(source)}};
}

const char* sideModeName(SideMode mode) {
  switch (mode) {
  case SideMode::Hidden: return "hidden";
  case SideMode::Fixed: return "fixed";
  case SideMode::Adaptive: return "adaptive";
  case SideMode::Fisher: return "fisher";
  }
  throw std::logic_error("先手効果のモードが不正です。");
}

void run(const std::vector<std::string>& arguments, int runID, const std::string& profile,
         const fs::path& model, Clock::time_point started) {
  const auto directory = fs::path("runs") / io::runDirectoryName(runID);
  if (!fs::is_directory(fs::symlink_status(directory.parent_path())) ||
      !fs::is_directory(fs::symlink_status(directory)))
    throw std::invalid_argument("runsとrunの保存先は通常のディレクトリにしてください。");
  const auto lockPath = directory.parent_path() / ("." + directory.filename().string() + ".lock");
  const io::RunLock lock(lockPath);
  const auto destination = directory / ("integrated_" + profile);
  if (fs::exists(fs::symlink_status(destination))) throw std::runtime_error("プロファイルの出力先がすでにあります。");

  const StagedRun stage(lockPath);
  const bool hidden = profile == "hidden";
  const auto playersPath = directory / "players.csv";
  const auto matchesPath = directory / "matches.csv";
  const auto conditionsPath = directory / "conditions.csv";
  std::vector<fs::path> paths{directory / "config.json", playersPath, matchesPath};
  if (!hidden) paths.push_back(conditionsPath);
  fs::path snapshot;
  if (!model.empty()) {
    io::neuralskill::requireRegularFile(model);
    snapshot = stage.path / "model.json";
    fs::copy_file(model, snapshot);
  }
  json inputs = json::array();
  for (const auto& path : paths) inputs.push_back(inputHash(path, path));
  if (!snapshot.empty()) inputs.push_back(inputHash(model, snapshot));
  const auto schedule = io::loadRatingConfig(runID, "TrueSkill", "runs", false, true);
  if (!hidden && !schedule.conditional)
    throw std::invalid_argument("先後を使うプロファイルには比較runの設定が必要です。");
  const auto saved = snapshot.empty() ? json{} : io::neuralskill::readModel(snapshot);
  const auto config = profileConfig(profile, runID, saved);
  json provenance = nullptr;
  if (!snapshot.empty()) {
    provenance = {{"input", inputs.back()}, {"training_run", saved.at("training_run")},
                  {"version", saved.at("version")}, {"curve", saved.at("curve")},
                  {"uses_side", saved.at("uses_side")}};
    if (saved.contains("training_log_loss")) provenance["training_log_loss"] = saved.at("training_log_loss");
    fs::remove(snapshot);
  }
  io::validatePlayersCsv(playersPath.string(), schedule.numPlayers);
  auto matches = io::readMatchesCsv(matchesPath.string(), schedule.numPlayers, schedule.matchesPerPlayer, schedule.period);
  if (!hidden) io::readConditionsCsv(conditionsPath.string(), matches);
  const auto rows = replay(stage.path, runID, schedule, config, matches);
  const json manifest{
    {"schema_version", 1}, {"run_id", runID}, {"profile", profile}, {"git_commit", PROJECT10_INTEGRATED_GIT_SHA},
    {"git_dirty", PROJECT10_INTEGRATED_GIT_DIRTY},
    {"arguments", arguments}, {"inputs", inputs}, {"model", provenance},
    {"rating_config", {{"mode", sideModeName(config.mode)}, {"slope", config.slope}, {"initial_side_mean", config.initial_side_mean},
      {"initial_side_variance", config.initial_side_variance}, {"player_drift_variance", config.player_drift_variance},
      {"initial_player_variance", config.initial_player_variance}}},
    {"elapsed_seconds", std::chrono::duration<double>(Clock::now() - started).count()},
    {"output_rows", rows}, {"status", "success"}
#ifdef PROJECT10_INTEGRATED_TEST_FAKE
    , {"test_fake", true}
#endif
  };
  std::ofstream file(stage.path / "manifest.json");
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file << manifest.dump(2) << '\n';
  file.close();
  fs::rename(stage.path, destination);
}
}  // namespace

int main(int argc, char** argv) {
  const auto started = Clock::now();
  try {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
      std::cout << usage << '\n';
      return 0;
    }
    if ((argc != 3 && argc != 4) || std::string_view(argv[1]) != "predict") throw std::invalid_argument(usage);
    const std::string profile = argv[2];
    const bool cold = profile == "cold" || profile == "cold-compat";
    if (!cold && profile != "reference-compat" && profile != "fixed" && profile != "adaptive" &&
        profile != "zero-start" && profile != "hidden") throw std::invalid_argument(usage);
    if (cold ? argc != 3 : argc != 4 || std::string_view(argv[3]).empty()) throw std::invalid_argument(usage);
#ifdef PROJECT10_INTEGRATED_TEST_FAKE
    if (!fs::equivalent(fs::current_path().parent_path(), PROJECT10_INTEGRATED_TEST_ROOT))
      throw std::invalid_argument("FakeはCTestの専用作業先で実行してください。");
#endif
    run({argv + 1, argv + argc}, io::resolveOrPromptRunID({}), profile, cold ? fs::path{} : fs::path(argv[3]), started);
  } catch (const std::exception& error) {
    std::cerr << "エラー: " << error.what() << '\n';
    return 1;
  }
}
