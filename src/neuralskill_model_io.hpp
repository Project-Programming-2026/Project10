#pragma once

#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <locale>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace project10::io::neuralskill {
namespace fs = std::filesystem;
using nlohmann::json;

inline void requireRegularFile(const fs::path& path) {
  if (!fs::is_regular_file(fs::symlink_status(path)))
    throw std::invalid_argument("NeuralSkillの入力は通常のファイルで指定してください: " + path.string());
}

inline json readModel(const fs::path& path) {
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

inline int readModelInteger(const json& saved, const char* field) {
  const auto& value = saved.at(field);
  const auto maximum = std::numeric_limits<int>::max();
  if (!value.is_number_integer() ||
      (value.is_number_unsigned() ? value.get<std::uint64_t>() > static_cast<std::uint64_t>(maximum) :
       value.get<std::int64_t>() < 0 || value.get<std::int64_t>() > maximum)) {
    throw std::invalid_argument(std::string("NeuralSkillのモデルの") + field + "はintの範囲の0以上の整数で指定してください。");
  }
  return value.get<int>();
}
}  // namespace project10::io::neuralskill
