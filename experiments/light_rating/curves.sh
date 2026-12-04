#!/bin/bash
# グラフ用：評価用10試行（プロビット）で、Glicko・全履歴推定の軽量版・TrueSkill Through Time方式（軽量版）の
# 評価時点ごとのMSEと推定の計算秒を、runs/comparisons/light_rating/ep_probit/results/curves.csv に書く。
# ep_compare.sh probit の作業ディレクトリ（履歴）を使う。既にあれば上書きせずに止まる。
# 使い方：curves.sh
set -euo pipefail
source "$(dirname "$0")/common.sh"
WORK=$(work_dir ep_probit)
cd "$WORK"
refuse_existing results/curves.csv
{
  echo "trial,method,window,width,sweeps,matches_per_player,mse,seconds"
  for t in $(seq 1 10); do
    "$ROOT/build/light_rating/ep_compare" "runs/run_$((4010 + t))" --matches "histories/$((2026113000 + 10 * t)).csv" \
      --curve ProbitEP:10:1.0:3 LogitMAP:10:210:3 Glicko:350:0 | grep "^curve" | sed "s/^curve,/$t,/"
  done
} > results/curves.csv
