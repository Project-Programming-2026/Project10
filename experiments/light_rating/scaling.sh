#!/bin/bash
# 長い履歴（各人1,000試合、評価時点100）で、推定の計算時間が履歴の長さでどう変わるかと、そのときのMSEを測る。
# 組み方は本実験と同じPR #41のスキルマッチ。シードは調整用の試行1と同じ基数を使う（値の選び直しには使わない）。
# 使い方：scaling.sh スキルマッチのCLI
# runは runs/comparisons/light_rating/work/runs/run_6001 に作り、結果は runs/comparisons/light_rating/results/ の
#   scaling_bench.csv（正式な関数の計時：全時点の合計と最後の1時点）
#   scaling_mse.csv（正式なCLIと評価器のMSE）
#   scaling_curves.csv（評価時点ごとのMSEと推定の計算秒。他の処理と重ならないよう1手法ずつ順に測る）
# に書く。どれかが既にあれば上書きせずに止まる。
set -euo pipefail
source "$(dirname "$0")/common.sh"
SKILL=$1
WORK=$(work_dir work)
ID=6001; SEED=2026112510
NAME=run_$ID
DIR=runs/$NAME
mkdir -p "$WORK/configs" "$WORK/runs" "$WORK/logs" "$OUT/results"
refuse_existing "$WORK/configs/$NAME" "$WORK/$DIR" "$OUT/results/scaling_bench.csv" "$OUT/results/scaling_mse.csv" \
  "$OUT/results/scaling_curves.csv"
cd "$WORK"
mkdir "configs/$NAME"
sed -e "s/@RUN_ID@/$ID/" -e "s/@SEED_ABILITY@/$((SEED + 1))/" -e "s/@SEED_MATCHING@/$((SEED + 2))/" \
  -e "s/@SEED_RESULT@/$((SEED + 3))/" -e "s/@INITIAL_RD@/250/" -e "s/@PERIOD@/10/" -e "s/@RD_GROWTH@/5/" \
  -e 's/"matches_per_player": 200,/"matches_per_player": 1000,/' \
  "$HERE/config.template.json" > "configs/$NAME/config.json"
grep -q '"matches_per_player": 1000,' "configs/$NAME/config.json"
LOG=logs/$ID.log
echo "$ID" | "$B/project10" > "$LOG" 2>&1
printf '%s\nGlicko2\nskill_matches.csv\ny\n' "$ID" | "$SKILL" >> "$LOG" 2>&1
# 生成器がこのrunに作ったランダムな対戦を、スキルマッチの対戦へ意図して置き換える。
mv -f "$DIR/skill_matches.csv" "$DIR/matches.csv"
shasum -a 256 "$DIR/matches.csv" >> logs/scaling_sha256.txt
{ echo "run_dir,estimator,total_seconds,last_checkpoint_seconds,rating_sum"
  "$ROOT/build/light_rating/bench" "$DIR" 1; } > "$OUT/results/scaling_bench.csv"
echo "estimator,matches_per_player,mse" > "$OUT/results/scaling_mse.csv"
for m in Glicko WholeHistory WholeHistory3 WholeHistory3W10; do
  name=$(echo "$m" | tr 'A-Z' 'a-z')
  case $m in
    Glicko) echo "$ID" | "$B/project10_glicko" >> "$LOG" 2>&1
            printf '%s\n%s\n' "$ID" "$m" | "$B/project10_evaluate" >> "$LOG" 2>&1 ;;
    *) rest=${m#WholeHistory}; sweeps=${rest%%W*}; window=; [ "$rest" != "${rest#*W}" ] && window=${rest#*W}
       "$B/project10_whole_history" "$ID" 210 "$name.csv" ${sweeps:+--sweeps "$sweeps"} ${window:+--window "$window"} \
         >> "$LOG" 2>&1
       "$B/project10_evaluate" --input "$m" "$ID" "$DIR/$name.csv" --name "${name}_$ID" >> "$LOG" 2>&1
       cp -n "runs/comparisons/${name}_$ID/series_0001_mse.csv" "$DIR/${name}_mse.csv" ;;
  esac
  awk -F, -v m="$m" 'NR > 1 { print m "," $2 "," $3 }' "$DIR/${name}_mse.csv" >> "$OUT/results/scaling_mse.csv"
  shasum -a 256 "$DIR/$name.csv" >> logs/scaling_sha256.txt
  rm "$DIR/$name.csv"  # 約1.7GBの予測CSV。ハッシュを記録し、MSEを出したあとで消す
done
echo "method,window,width,sweeps,matches_per_player,mse,seconds" > "$OUT/results/scaling_curves.csv"
for spec in Glicko:250:5 LogitMAP:10:210:3 LogitEP:10:210:3 ProbitEP:10:1.0:3 LogitMAP:0:210:3 LogitMAP:0:210:0; do
  "$ROOT/build/light_rating/ep_compare" "$DIR" --curve "$spec" | grep "^curve" | sed "s/^curve,//" \
    >> "$OUT/results/scaling_curves.csv"
done
