#pragma once

#include <cmath>
#include <stdexcept>
#include <vector>

namespace project10::ratings {

// Hiddenはz=0、Fixedは先手効果を固定、Adaptiveは共同更新。Fisherは後続実装用。
enum class SideMode { Hidden, Fixed, Adaptive, Fisher };

// meanは正規化レート単位、varianceはその二乗単位の分散。
struct Marginal { double mean; double variance; };

struct RatingConfig {
  double slope = 1.0;  // プロビットの正の傾き。
  SideMode mode = SideMode::Adaptive;
  double initial_side_mean = 0.0;
  double initial_side_variance = 0.5;
  double player_drift_variance = 0.0;  // observe時だけ出場者に加える分散。
  double initial_player_variance = 2.0;
};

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

class IntegratedRating {
public:
  // 2人以上を平均0で初期化する。不正・非有限の設定には例外を送出する。
  // slopeと個人初期分散は正。player_drift_varianceは0以上。
  // Hiddenの先手平均と分散、Fixedの先手分散は0。Adaptiveの先手初期分散は正。
  // P0では未実装のFisherを指定すると例外。
  IntegratedRating(int num_players, RatingConfig cfg);
  // 同じ選手同士、範囲外ID、モードに合わないzは例外。状態は参照のみ。
  // 先後を等重みで平均する場合はz=±1で別々に予測する。
  Forecast predict(const Fixture&) const;
  // result_a=1はA勝利、0はB勝利。1観測を反映し、入力・数値エラー時は状態を保持する。
  void observe(const Fixture&, int result_a);
  // 現在の個人状態を値で返す。範囲外IDには例外を送出する。
  Marginal player(int id) const;
  // 現在の先手効果を値で返す。
  Marginal side() const;

private:
  RatingConfig config_;
  std::vector<Marginal> players_;
  Marginal side_;
};
}  // namespace project10::ratings
