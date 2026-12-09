#pragma once

#include <cmath>
#include <stdexcept>

namespace project10::ratings {

// IDは0以上num_players未満。z=+1はA先手、-1はB先手、0はHidden専用。
struct Fixture { int player_a, player_b, z; };

// Aの勝率と、A勝利・B勝利それぞれの自然対数確率。
struct Forecast { double p_a, log_p_a, log_p_b; };

// 丸めによる勝率の端点を許容し、両側の対数確率と向きを検査する。
inline void validateForecast(const Forecast& p) {
  if (!(p.p_a >= 0.0 && p.p_a <= 1.0) || !std::isfinite(p.log_p_a) ||
      !std::isfinite(p.log_p_b) || p.log_p_a > 0.0 || p.log_p_b > 0.0)
    throw std::domain_error("勝率または対数確率が不正です。");
  constexpr double tolerance = 1e-12;
  const double a = std::exp(p.log_p_a), b = std::exp(p.log_p_b);
  if (std::abs(a - p.p_a) > tolerance || std::abs(b - (1.0 - p.p_a)) > tolerance ||
      std::abs(a + b - 1.0) > tolerance)
    throw std::domain_error("勝率と対数確率が一致しません。");
}

}  // namespace project10::ratings
