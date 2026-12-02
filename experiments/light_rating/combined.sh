#!/bin/bash
# 組み合わせの比較：効果があった変更を重ねた版を、Glicko（初期RD 350・rd_growth 0、各人10試合ごとの期間）を基準に、
# 同じ評価用10試行で並べて測る。ep_compare.shで作った作業先（履歴）を使う。
# 使い方：combined.sh ep_compare.shの作業ディレクトリ
#   Glicko側：初期RD 250＋rd_growth 5
#   全履歴推定側：全履歴推定（収束まで）→ 3回＋直近10時点（軽量化）→ ＋EP／＋正規分布のモデル → 両方（すべて）
#   参考：すべての精度の変更を、軽量化なし（収束まで・全試合）で
# 出力：作業ディレクトリのresults/combined.csv（列：trial,method,window,width,sweeps,mse,log_likelihood,seconds）
set -euo pipefail
WORK=$1
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BIN=$ROOT/build/light_rating/ep_compare
cd "$WORK"
specs=(
  "Glicko:350:0"        # 基準
  "Glicko:250:5"        # Glickoで効果があった変更（初期RD・rd_growth）
  "LogitMAP:0:210:0"    # 全履歴推定（変更前）
  "LogitMAP:10:210:3"   # ＋軽量化（3回・直近10時点）
  "LogitEP:10:210:3"    # ＋軽量化＋EP
  "ProbitMAP:10:1.0:3"  # ＋軽量化＋正規分布のモデル
  "ProbitEP:10:1.0:3"   # ＋軽量化＋EP＋正規分布のモデル（すべて）
  "ProbitEP:0:1.0:0"    # 参考：EP＋正規分布のモデル（軽量化なし）
)
echo "trial,method,window,width,sweeps,mse,log_likelihood,seconds" > results/combined.csv
for t in $(seq 1 10); do
  id=$((4010 + t)); seed=$((2026113000 + 10 * t))
  for spec in "${specs[@]}"; do echo "$t $id $seed $spec"; done
done | xargs -P 6 -L 1 sh -c '"$0" "runs/run_$2" --matches "histories/$3.csv" "$4" | sed "s/^/$1,/" > "results/combined_$1_$(echo "$4" | tr ":." "__").csv"' "$BIN"
cat results/combined_*_*.csv >> results/combined.csv
rm results/combined_*_*.csv
