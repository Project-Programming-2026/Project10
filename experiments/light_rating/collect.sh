#!/bin/bash
# plan.shの行を標準入力から読み、作業ディレクトリのMSE CSVを1つの縦長CSVへまとめて標準出力に書く。
# 使い方：plan.sh 段階 | collect.sh（作業ディレクトリは runs/comparisons/light_rating/work。出力は標準出力）
# 列：phase,run_id,trial,seed_base,initial_rd,period,rd_growth,estimator,matches_per_player,mse
set -euo pipefail
source "$(dirname "$0")/common.sh"
WORK=$(work_dir work)
while read -r phase id trial seed rd period growth methods; do
  dir=$WORK/runs/$(printf 'run_%04d' "$id")
  for m in $methods; do
    file=$dir/$(echo "$m" | tr 'A-Z' 'a-z')_mse.csv
    # ヘッダーを除き、run IDと20時点がそろっていることを確かめてから書く。
    awk -F, -v p="$phase" -v id="$id" -v t="$trial" -v s="$seed" -v rd="$rd" -v pe="$period" -v c="$growth" -v e="$m" '
      FNR == 1 { next }
      $1 != id { print "run_id mismatch in " FILENAME > "/dev/stderr"; exit 1 }
      { printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n", p, id, t, s, rd, pe, c, e, $2, $3; n++ }
      END { if (n != 20) { print "expected 20 checkpoints in " FILENAME > "/dev/stderr"; exit 1 } }' "$file"
  done
done
