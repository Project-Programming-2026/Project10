// 保存済みのmatches.csvとconditions.csvから、マッチングの診断指標を
// 評価間隔ごとに集計し、runs/run_XXXX/diagnostics.csvへ新規保存する。
#include "project10/evaluation/matching_diagnostics.hpp"
#include "project10/io/config.hpp"
#include "project10/io/csv.hpp"
#include "project10/io/rating_cli.hpp"
#include "project10/io/run_lock.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace fs = std::filesystem;
namespace io = project10::io;

namespace {

void writeDiagnostics(const fs::path& path,
  const std::vector<project10::evaluation::MatchingDiagnostics>& rows) {
  std::ofstream file(path);
  if (!file.is_open()) throw std::runtime_error("診断結果の一時ファイルを開けません: " + path.string());
  file << "round,components,max_component,mean_unique_opponents,repeat_rate,mean_abs_side_imbalance\n";
  file << std::setprecision(std::numeric_limits<double>::max_digits10);
  for (const auto& row : rows) {
    file << row.round << ',' << row.components << ',' << row.maxComponent << ','
      << row.meanUniqueOpponents << ',' << row.repeatRate << ',' << row.meanAbsSideImbalance << '\n';
  }
  file.close();
  if (!file) throw std::runtime_error("診断結果を書き込めません: " + path.string());
}

}  // namespace

int main(int argc, char**) {
  try {
    if (argc != 1) {
      std::cerr << "使い方: project10_matching_diagnostics（run IDは標準入力から読みます）\n";
      return 2;
    }
    const int runID = io::resolveOrPromptRunID({});
    const auto runDir = fs::path("runs") / io::runDirectoryName(runID);
    const auto lockPath = fs::path("runs") / ("." + runDir.filename().string() + ".lock");
    const io::RunLock lock(lockPath);
    // 人数・総ラウンド数・評価間隔・更新期間だけを読む。手法名は出力名を使わない指定の検証用。
    const auto schedule = io::loadRatingConfig(runID, "TrueSkill", "runs", false, true);
    const auto conditionsPath = runDir / "conditions.csv";
    if (!fs::is_regular_file(fs::symlink_status(conditionsPath))) {
      throw std::runtime_error("先後の回数差を求めるには通常ファイルのconditions.csvが必要です。");
    }
    auto matches = io::readMatchesCsv((runDir / "matches.csv").string(),
      schedule.numPlayers, schedule.matchesPerPlayer, schedule.period);
    io::readConditionsCsv(conditionsPath.string(), matches);
    const auto rows = project10::evaluation::diagnoseMatching(
      matches, schedule.numPlayers, schedule.interval);

    const auto output = runDir / "diagnostics.csv";
    if (fs::exists(fs::symlink_status(output))) {
      throw std::runtime_error("診断結果がすでに存在します。上書きしません: " + output.string());
    }
    io::StagedOutputFile stage(output, runDir, lockPath, "診断結果");
    writeDiagnostics(stage.tempPath(), rows);
    stage.publish();
    std::cout << "診断結果: " << output.string() << "（" << rows.size() << "行）\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "エラー: " << error.what() << '\n';
    return 1;
  }
}
