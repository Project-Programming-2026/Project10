#!/bin/bash
# この実験の全手順を順に実行する。リポジトリ直下で実行する。
# 出力はすべて runs/comparisons/light_rating/（Gitの対象外）に書き、既存のrun・設定・CSV・グラフは上書きしない。
# 途中で止まった場合は、出力先を確かめてから、残りの手順を個別に実行する。全体で数十分かかり、作業領域は約3GBになる。
# 使い方：bash experiments/light_rating/reproduce.sh
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
cd "$ROOT"
bash "$HERE/build.sh"
SKILL=$ROOT/build/light_rating/pr41/build/project10_skill_matching
# 本実験：試行ごとの履歴 → 各段階のrun → 集計
bash "$HERE/plan.sh" histories | xargs -P 6 -L 1 bash "$HERE/history.sh" work "$SKILL"
for phase in reference rd_tuning rd_evaluation period_tuning growth_tuning growth_evaluation sweeps_tuning \
             sweeps_evaluation window_tuning window_evaluation parallel_glicko; do
  bash "$HERE/plan.sh" "$phase" | xargs -P 6 -L 1 bash "$HERE/run.sh"
done
bash "$HERE/summarize.sh"
bash "$HERE/scaling.sh" "$SKILL"
# 文献の手法との比較・並列の比較・組み合わせの比較（生成モデルごと）
for model in probit logistic; do
  bash "$HERE/ep_compare.sh" "$model" "$SKILL"
  bash "$HERE/parallel.sh" "$model"
  bash "$HERE/combined.sh" "$model" evaluation
  bash "$HERE/combined.sh" "$model" confirmation "$SKILL"
done
bash "$HERE/curves.sh"
python3 "$HERE/plot.py"
