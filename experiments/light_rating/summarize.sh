#!/bin/bash
# 本実験（plan.shの各段階）のrunから、集計を runs/comparisons/light_rating/results/ に書く。既にあれば上書きせずに止まる。
#   mse.csv       全runの評価時点ごとのMSE（collect.sh）
#   bench.csv     評価用10試行の推定だけの計算時間（bench、各5回の中央値）
#   diagnose.csv  Glickoが劣る原因の切り分け（調整用5試行、diagnose）
# 使い方：summarize.sh
set -euo pipefail
source "$(dirname "$0")/common.sh"
WORK=$(work_dir work)
R=$OUT/results
mkdir -p "$R"
refuse_existing "$R/mse.csv" "$R/bench.csv" "$R/diagnose.csv"
PHASES="reference rd_tuning rd_evaluation period_tuning growth_tuning growth_evaluation sweeps_tuning sweeps_evaluation"
PHASES="$PHASES window_tuning window_evaluation parallel_glicko"
{
  echo "phase,run_id,trial,seed_base,initial_rd,period,rd_growth,estimator,matches_per_player,mse"
  for phase in $PHASES; do bash "$HERE/plan.sh" "$phase" | bash "$HERE/collect.sh"; done
} > "$R/mse.csv"
{
  echo "run_dir,estimator,total_seconds,last_checkpoint_seconds,rating_sum"
  for t in $(seq 1 10); do "$ROOT/build/light_rating/bench" "$WORK/runs/run_$((4100 + t))" 5; done
} > "$R/bench.csv"
{
  echo "trial,matches_per_player,Glicko,SelfGlicko,Iterated,TrueOpponent,PeriodJoint,WholeHistory"
  for t in 1 2 3 4 5; do "$ROOT/build/light_rating/diagnose" "$WORK/runs/run_480$t" | tail -n +2 | sed "s/^/$t,/"; done
} > "$R/diagnose.csv"
