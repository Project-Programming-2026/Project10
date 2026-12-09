#pragma once

#include "project10/ratings/integrated.hpp"

#include <vector>

namespace project10::ratings {

using namespace std;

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
// invalid_argumentを送出する。
// 新しい集団の初期平均の設定、学習データの読込、alphaの選択は行わない。
double estimateInitialVariance(
    const vector<Marginal>& trainingMarginals,
    double alpha);

} // namespace project10::ratings
