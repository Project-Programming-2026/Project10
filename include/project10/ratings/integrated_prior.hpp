#pragma once

#include "project10/ratings/integrated.hpp"

#include <vector>

namespace project10::ratings {

// 独立した学習runで得られた各選手の推定周辺分布から、
// 新しい集団に使用する個人初期分散を推定する。
//
// T  = (1/N) * Σ(mean_i^2 + variance_i)
// V0 = (1 - alpha) * 2 + alpha * T
// 最終的なV0は[1, 4]に制限する。
//
// trainingMarginals: 同一尺度・同一時点の学習runの推定平均と分散。
// alpha: 混合係数。仕様書で指定された0、0.25、0.5のみ受け付ける。
// 戻り値: 新しい集団に共通して用いる個人初期分散。
//
// データが空、非有限値を含む、分散が負、alphaが規定値以外の場合は
// std::invalid_argumentを送出する。
// 新しい集団の初期平均の設定、学習データの読込、alphaの選択は行わない。
double estimateInitialVariance(
    const std::vector<Marginal>& trainingMarginals,
    double alpha);

// 上式のT（母平均0の二次モーメント）を返す。出力の記録用。
// データが空、非有限値を含む、分散が負の場合はstd::invalid_argumentを送出する。
double referenceSecondMoment(const std::vector<Marginal>& trainingMarginals);

// 1つのalphaで開発用runを再生したときの、試合前Log Lossの平均。
struct AlphaCandidate {
  double alpha;
  double development_log_loss;
};

// alpha=0、0.25、0.5を1件ずつ受け取り、開発用の試合前Log Lossが最小のalphaを返す。
// 同値なら小さいalpha（標準の初期分散2に近い側）を選ぶ。
// 候補の欠落・重複・規定外のalpha、非有限または負のLog Lossは
// std::invalid_argumentを送出する。Log Lossの計算と再生は呼び出し側が行う。
double chooseAlpha(const std::vector<AlphaCandidate>& candidates);

} // namespace project10::ratings
