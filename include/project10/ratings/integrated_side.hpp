#pragma once

namespace project10::ratings {

// 先手効果の Fisher scoring 更新で使う設定値（仕様書 4.2・9.4 節）。
// Advantage-Elo の OnlineNewton と同じ考え方（ズレを積み上げた情報量で割る更新）を
// プロビットモデルの先手効果 h に適用するための設定をまとめる。
struct FisherConfig {
  // 古い試合の重みをどれだけ残すかを決める忘却係数 rho ∈ (0, 1]。1.0 で忘れない。
  double rho = 1.0;
  // 0 割りや序盤の大きすぎる更新を防ぐための小さな正の数 lambda_0 > 0。
  double ridge = 1e-6;
  // 更新幅の倍率 eta > 0。
  double learning_rate = 1.0;
  // 1 試合あたりの先手効果の変化量の上限（正の有限値）。
  double max_step = 0.1;
  // 先手効果 h の絶対値の上限（[-max_abs_side, +max_abs_side] に収める）。
  double max_abs_side = 3.0;
};

// 先手効果の Fisher scoring 更新で保持する状態。
// mean は先手効果の推定値 h、information は積み上げた情報量 H_t > 0 を表す。
struct FisherState {
  double mean = 0.0;
  double information = 10.0;
};

// 1 試合の試合前状態から求める予測勝率・ズレの向き（勾配 g_t）・情報量 I_t。
struct FisherStep {
  double p_a = 0.5;
  double gradient = 0.0;
  double information = 0.0;
};

// 試合前の平均差 u と合成標準偏差 c（先手効果の分散 v_h = 0 とした値）、
// 先後ラベル z ∈ {-1, 0, +1}、勝敗 result_a ∈ {0, 1} から、
// 予測勝率 p_a = Phi(u / c)、勾配 g_t、その試合から得られる情報量 I_t を計算する。
// z = 0 のときは先手情報がないため gradient = 0, information = 0 を返す。
FisherStep calculateSideFisherStep(double u, double c, int z, int result_a);

// Fisher scoring により先手効果の状態 (mean, information) だけを更新して返す。
// 入力状態 old や選手レートは変更せず、z = 0 のときは old をそのまま返す。
// 不正な設定・非有限値・数値あふれを検出した場合は例外を送出する。
FisherState updateSideFisher(
  FisherState old,
  double u,
  double c,
  int z,
  int result_a,
  const FisherConfig& cfg = FisherConfig{}
);

}  // namespace project10::ratings
