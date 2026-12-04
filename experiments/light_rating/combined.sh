#!/bin/bash
# 組み合わせの比較：効果があった変更を重ねた版を、Glicko（初期RD 350・rd_growth 0、各人10試合ごとの期間）を基準に、
# 同じ評価用10試行で並べて測る。ep_compare.shで作った作業先（履歴）を使う。
# 使い方：combined.sh 生成モデル（probit または logistic） 試行（evaluation または confirmation） [スキルマッチのCLI]
# evaluationは組み合わせを選ぶときに見た評価用10試行、confirmationは新しいシードの10試行（CLIを渡し、履歴も作る）。ep_compare.shで作った runs/comparisons/light_rating/ep_生成モデル を使う
#   Glicko側：初期RD 250＋rd_growth 5
#   全履歴推定側：全履歴推定（収束まで）→ 3回＋直近10時点（軽量化）→ ＋EP／＋正規分布のモデル → 両方（すべて）
#   参考：すべての精度の変更を、軽量化なし（収束まで・全試合）で
# 出力：作業ディレクトリのresults/combined_試行.csv（列：trial,method,window,width,sweeps,mse,log_likelihood,seconds）
set -euo pipefail
source "$(dirname "$0")/common.sh"
WORK=$(work_dir "ep_$1")
BIN=$ROOT/build/light_rating/ep_compare
cd "$WORK"
SET=$2
case $SET in
  evaluation) firstID=4010; firstSeed=2026113000 ;;
  confirmation) firstID=4020; firstSeed=2026120200 ;;
  *) echo "試行は evaluation か confirmation を指定してください" >&2; exit 1 ;;
esac
refuse_existing "results/combined_$SET.csv"
if [ "$SET" = confirmation ]; then
  bash "$HERE/plan.sh" confirmation_histories | TEMPLATE="$WORK/template.json" xargs -P 6 -L 1 bash "$HERE/history.sh" "ep_$1" "$3"
fi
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
echo "trial,method,window,width,sweeps,mse,log_likelihood,seconds" > "results/combined_$SET.csv"
for t in $(seq 1 10); do
  id=$((firstID + t)); seed=$((firstSeed + 10 * t))
  for spec in "${specs[@]}"; do echo "$t $id $seed $spec"; done
done | xargs -P 6 -L 1 sh -c '"$0" "runs/run_$2" --matches "histories/$3.csv" "$4" | sed "s/^/$1,/" > "results/part_$1_$(echo "$4" | tr ":." "__").csv"' "$BIN"
cat results/part_*.csv >> "results/combined_$SET.csv"
rm results/part_*.csv  # このスクリプトが作った試行ごとの途中結果だけ
