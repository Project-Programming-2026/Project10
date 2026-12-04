#!/bin/bash
# 文献の手法（TrueSkill Through Timeのモデル・推論）と今の全履歴推定を、1か所ずつ変えて比べる。
# 使い方：ep_compare.sh 生成モデル（probit または logistic） スキルマッチのCLI
# 作業ディレクトリは runs/comparisons/light_rating/ep_生成モデル（common.sh）。既にあれば上書きせずに止まる。
#   1. 生成モデルに合わせた設定のテンプレートで、調整用5試行・評価用10試行のスキルマッチの履歴を作る
#      （probitは本実験と同じ設定。logisticは model=logistic_1d、logistic_scale=0.7796968012336761）
#   2. 調整用5試行で、各手法の事前分布の幅を、次の時点の予測の平均対数尤度が最大になる値に決める（真の値は使わない）
#   3. 評価用10試行で、決めた幅の各手法を測る。参考に、本実験で真の値を使って選んだRD 210の全履歴推定も測る
# どの手法も、各評価時点3回の更新と、直近10時点の試合だけを更新する固定ラグを使う。
# 出力：作業ディレクトリのresults/{tuning,evaluation,chosen}.csv
set -euo pipefail
source "$(dirname "$0")/common.sh"
MODEL=$1; SKILL=$2
case $MODEL in probit|logistic) ;; *) echo "生成モデルは probit か logistic を指定してください" >&2; exit 1 ;; esac
WORK=$(work_dir "ep_$MODEL")
BIN=$ROOT/build/light_rating/ep_compare
refuse_existing "$WORK"
mkdir -p "$WORK/results"
case $MODEL in
  probit) cp "$HERE/config.template.json" "$WORK/template.json" ;;
  logistic)
    sed -e 's/"model": "probit_1d",/"model": "logistic_1d",/' \
      -e 's/"performance_std": 1.0,/"logistic_scale": 0.7796968012336761,/' \
      "$HERE/config.template.json" > "$WORK/template.json"
    grep -q '"logistic_scale"' "$WORK/template.json" ;;
  *) echo "生成モデルは probit か logistic を指定してください" >&2; exit 1 ;;
esac
bash "$HERE/plan.sh" histories | TEMPLATE="$WORK/template.json" xargs -P 6 -L 1 bash "$HERE/history.sh" "ep_$MODEL" "$SKILL"

GRID_RD="180 195 210 225 240"        # LogitMAP・LogitEPの事前分布のRD（レート尺度）
GRID_SIGMA="0.85 0.9 1.0 1.1 1.2"    # ProbitMAP・ProbitEPのσ0（β=1）
specs=()
for rd in $GRID_RD; do specs+=("LogitMAP:10:$rd" "LogitEP:10:$rd"); done
for s in $GRID_SIGMA; do specs+=("ProbitMAP:10:$s" "ProbitEP:10:$s"); done
cd "$WORK"
echo "trial,method,window,width,sweeps,mse,log_likelihood,seconds" > results/tuning.csv
for t in 1 2 3 4 5; do
  id=$((4000 + t)); seed=$((2026112500 + 10 * t))
  "$BIN" "runs/run_$id" --matches "histories/$seed.csv" "${specs[@]}" | sed "s/^/$t,/" > "results/tuning_$t.csv" &
done
wait
cat results/tuning_[1-5].csv >> results/tuning.csv
rm results/tuning_[1-5].csv
# 手法ごとに、調整用5試行の平均対数尤度が最大の幅を選ぶ
awk -F, 'NR > 1 { key = $2 "," $4; sum[key] += $7; count[key]++ }
  END {
    for (key in sum) { split(key, part, ","); mean = sum[key] / count[key]
      if (!(part[1] in best) || mean > best[part[1]]) { best[part[1]] = mean; width[part[1]] = part[2] } }
    print "method,width,log_likelihood"
    for (m in best) printf "%s,%s,%.8f\n", m, width[m], best[m]
  }' results/tuning.csv > results/chosen.csv
chosen=("LogitMAP:10:210")
while IFS=, read -r method width _; do
  [ "$method" = method ] || chosen+=("$method:10:$width")
done < results/chosen.csv
echo "trial,method,window,width,sweeps,mse,log_likelihood,seconds" > results/evaluation.csv
for t in $(seq 1 10); do
  id=$((4010 + t)); seed=$((2026113000 + 10 * t))
  "$BIN" "runs/run_$id" --matches "histories/$seed.csv" "${chosen[@]}" | sed "s/^/$t,/" > "results/evaluation_$t.csv" &
done
wait
for t in $(seq 1 10); do cat "results/evaluation_$t.csv"; rm "results/evaluation_$t.csv"; done >> results/evaluation.csv
