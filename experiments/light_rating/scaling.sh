#!/bin/bash
# 長い履歴（各人1,000試合、評価時点100）で、推定の計算時間が履歴の長さでどう変わるかと、そのときのMSEを測る。
# 組み方は本実験と同じPR #41のスキルマッチ。シードは調整用の試行1と同じ基数を使う（値の選び直しには使わない）。
# 使い方：scaling.sh 作業ディレクトリ スキルマッチのCLI
# 出力：作業ディレクトリのlogs/scaling_bench.csv（benchの出力）と、runs/run_6001/*_mse.csv
set -euo pipefail
WORK=$1; SKILL=$2
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
B=$ROOT/build/release
ID=6001; SEED=2026112510
DIR=runs/run_$ID
mkdir -p "$WORK/configs/run_$ID" "$WORK/logs"
cd "$WORK"
sed -e "s/@RUN_ID@/$ID/" -e "s/@SEED_ABILITY@/$((SEED + 1))/" -e "s/@SEED_MATCHING@/$((SEED + 2))/" \
  -e "s/@SEED_RESULT@/$((SEED + 3))/" -e "s/@INITIAL_RD@/250/" -e "s/@PERIOD@/10/" -e "s/@RD_GROWTH@/5/" \
  -e 's/"matches_per_player": 200,/"matches_per_player": 1000,/' \
  "$ROOT/experiments/light_rating/config.template.json" > "configs/run_$ID/config.json"
grep -q '"matches_per_player": 1000,' "configs/run_$ID/config.json"
LOG=logs/$ID.log
: > "$LOG"
echo "$ID" | "$B/project10" >> "$LOG" 2>&1
printf '%s\nGlicko2\nskill_matches.csv\ny\n' "$ID" | "$SKILL" >> "$LOG" 2>&1
mv "$DIR/skill_matches.csv" "$DIR/matches.csv"
shasum -a 256 "$DIR/matches.csv" >> logs/scaling_sha256.txt
"$ROOT/build/light_rating/bench" "$DIR" 1 > logs/scaling_bench.csv
for m in Glicko WholeHistory WholeHistory3 WholeHistory3W10; do
  name=$(echo "$m" | tr 'A-Z' 'a-z')
  case $m in
    Glicko) echo "$ID" | "$B/project10_glicko" >> "$LOG" 2>&1
            printf '%s\n%s\n' "$ID" "$m" | "$B/project10_evaluate" >> "$LOG" 2>&1 ;;
    *) rest=${m#WholeHistory}; sweeps=${rest%%W*}; window=; [ "$rest" != "${rest#*W}" ] && window=${rest#*W}
       "$B/project10_whole_history" "$ID" 210 "$name.csv" ${sweeps:+--sweeps "$sweeps"} ${window:+--window "$window"} \
         >> "$LOG" 2>&1
       "$B/project10_evaluate" --input "$m" "$ID" "$DIR/$name.csv" --name "${name}_$ID" >> "$LOG" 2>&1
       cp "runs/comparisons/${name}_$ID/series_0001_mse.csv" "$DIR/${name}_mse.csv" ;;
  esac
  shasum -a 256 "$DIR/$name.csv" >> logs/scaling_sha256.txt
  rm "$DIR/$name.csv"
done
