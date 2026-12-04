#!/bin/bash
# 並列の比較：変更前の全履歴推定（収束まで・全試合・事後最頻値・ロジスティック・RD 210）から、1か所だけ変えた版を
# 同じ評価用10試行で並べて測る。ep_compare.shで作った作業先（履歴と選んだ幅）を使う。
# 使い方：parallel.sh 生成モデル（probit または logistic）。ep_compare.shで作った runs/comparisons/light_rating/ep_生成モデル を使う
#   変える1か所：更新回数（3回）、固定ラグ（直近10時点）、推論（EP）、モデル（出来が正規分布、σ0 1.0）、
#   事前分布の幅の選び方（対数尤度で選んだ値。選んだ値が210なら基準と同じなので省く）。
#   参考に、2か所以上を変えた組み合わせも測る。
# モデルを変えた版のσ0 1.0は、RD 210（Glicko-2尺度で210/173.7178 ≈ 1.209）を、ロジスティックをプロビットで近似する
# 係数 1.7/√2 ≈ 1.202 で割った値（≈ 1.006）に相当する。
# 出力：作業ディレクトリのresults/parallel.csv（列：trial,method,window,width,sweeps,mse,log_likelihood,seconds）
set -euo pipefail
source "$(dirname "$0")/common.sh"
WORK=$(work_dir "ep_$1")
BIN=$ROOT/build/light_rating/ep_compare
cd "$WORK"
refuse_existing "results/parallel.csv"
chosenRD=$(awk -F, '$1 == "LogitMAP" { print $2 }' results/chosen.csv)
specs=(
  "LogitMAP:0:210:0"   # 基準
  "LogitMAP:0:210:3"   # 更新回数だけ
  "LogitMAP:10:210:0"  # 固定ラグだけ
  "LogitEP:0:210:0"    # 推論だけ
  "ProbitMAP:0:1.0:0"  # モデルだけ
  "LogitMAP:10:210:3"  # 参考：更新回数＋固定ラグ（今の軽い版）
  "LogitEP:10:210:3"   # 参考：更新回数＋固定ラグ＋推論
)
if [ "$chosenRD" != 210 ]; then
  specs+=("LogitMAP:0:$chosenRD:0" "LogitEP:10:$chosenRD:3")  # 幅の選び方だけ／参考：4か所
fi
echo "trial,method,window,width,sweeps,mse,log_likelihood,seconds" > results/parallel.csv
for t in $(seq 1 10); do
  id=$((4010 + t)); seed=$((2026113000 + 10 * t))
  for spec in "${specs[@]}"; do echo "$t $id $seed $spec"; done
done | xargs -P 6 -L 1 sh -c '"$0" "runs/run_$2" --matches "histories/$3.csv" "$4" | sed "s/^/$1,/" > "results/parallel_$1_$(echo "$4" | tr ":" "_").csv"' "$BIN"
cat results/parallel_*_*.csv >> results/parallel.csv
rm results/parallel_*_*.csv
