#pragma once

#include "project10/io/config.hpp"
#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace project10::experiment {

namespace fs = std::filesystem;
using nlohmann::json;

struct Options {
  fs::path executable;
  std::size_t jobs = 1;
  bool reuse = false;
  bool png = false;
  std::string name = "graphs";
  std::string gnuplot = "gnuplot";
};

struct Condition {
  int id;
  int cohort;
  const char* role;
  int side;
  bool skill;
};

std::vector<Condition> plan(const std::string& preset, int base);
void prepare(const std::string& preset, int base, const simulation::WinProbabilityModel& model);
struct Config {
  io::SimulationConfig simulation;
  io::RatingConfig schedule;
  int base;
  std::string preset;
  Condition condition;
};
Config load(int id);

void run(int id, const std::string& mode, const Options& options);
void summarize(int base, const Options& options);

fs::path runDirectory(int id);
bool pathExists(const fs::path& path);
void validateName(const std::string& name);
std::string hashFile(const fs::path& path);
json readJson(const fs::path& path);
void writeJson(const fs::path& path, const json& value);
json hashTree(const fs::path& root, const fs::path& excluded = {});
void verifyTree(const fs::path& root, const json& manifest);
inline constexpr int kManifestVersion = 1;
inline constexpr char kBaselineMethod[] = "NeuralSkillProbit";

}  // namespace project10::experiment
