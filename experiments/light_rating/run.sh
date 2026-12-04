#!/bin/bash
# plan.shの1行を実行する：設定を作る → 正式な生成器 → 対戦履歴を試行の共通履歴に差し替える →
# 正式なCLIで予測 → 共通のMSE評価 → 予測CSVのハッシュを記録して削除。
# 使い方：run.sh 段階 runID 試行 シードの基数 初期RD 更新期間 rd_growth 手法...
# 作業ディレクトリは runs/comparisons/light_rating/work（common.sh）。同じrunや設定があれば上書きせずに止まる。
# 共通履歴のperiod_idだけを、このrunの更新期間に合わせて付け直す（対戦と勝敗は変えない）。
# 予測CLIの実行時間（秒、壁時計、予測CSVの書き出しを含む）をlogs/time.txtに追記する。
set -euo pipefail
source "$(dirname "$0")/common.sh"
PHASE=$1; ID=$2; TRIAL=$3; SEED=$4; RD=$5; PERIOD=$6; GROWTH=$7; shift 7; METHODS=$*
WORK=$(work_dir work)
NAME=$(printf 'run_%04d' "$ID")
DIR=runs/$NAME
mkdir -p "$WORK/configs" "$WORK/runs" "$WORK/logs"
cd "$WORK"
refuse_existing "configs/$NAME" "$DIR" "logs/$ID.log"
[ -f "histories/$SEED.csv" ] || { echo "履歴がありません（先に plan.sh histories を実行）: histories/$SEED.csv" >&2; exit 1; }
mkdir "configs/$NAME"
sed -e "s/@RUN_ID@/$ID/" -e "s/@SEED_ABILITY@/$((SEED + 1))/" -e "s/@SEED_MATCHING@/$((SEED + 2))/" \
  -e "s/@SEED_RESULT@/$((SEED + 3))/" -e "s/@INITIAL_RD@/$RD/" -e "s/@PERIOD@/$PERIOD/" -e "s/@RD_GROWTH@/$GROWTH/" \
  "$HERE/config.template.json" > "configs/$NAME/config.json"
now() { perl -MTime::HiRes=time -e 'printf "%.3f", time'; }
LOG=logs/$ID.log
echo "$ID" | "$B/project10" > "$LOG" 2>&1
half=$(($(wc -l < "$DIR/players.csv") / 2))  # 1ラウンドの試合数（ヘッダー行を除いた人数の半分）
# 生成器がこのrunに作ったランダムな対戦だけを、試行の共通履歴（スキルマッチ）へ意図して置き換える（>|）。
awk -F, -v OFS=, -v per=$((PERIOD * half)) 'NR == 1 { print; next } { $2 = int($1 / per); print }' \
  "histories/$SEED.csv" >| "$DIR/matches.csv"
cut -d, -f1,3- "$DIR/matches.csv" | shasum -a 256 | sed "s/-$/$ID/" >> logs/matches_sha256.txt
for m in $METHODS; do
  name=$(echo "$m" | tr 'A-Z' 'a-z')
  file=$name.csv
  start=$(now)
  case $m in
    Glicko2) "$B/project10_predict" "$ID" "$m" >> "$LOG" 2>&1 ;;
    Glicko) echo "$ID" | "$B/project10_glicko" >> "$LOG" 2>&1 ;;
    # 全履歴推定（事前分布のRD 210）。WholeHistory[K][WL]：Kは各評価時点の更新回数（--sweeps、なければ収束まで）、
    # Lは保持する評価時点の数（--window、なければ全試合を保持）。例：WholeHistory3W5
    WholeHistory|WholeHistory[1-9]*)
      rest=${m#WholeHistory}
      sweeps=${rest%%W*}
      window=; [ "$rest" != "${rest#*W}" ] && window=${rest#*W}
      "$B/project10_whole_history" "$ID" 210 "$file" ${sweeps:+--sweeps "$sweeps"} ${window:+--window "$window"} \
        >> "$LOG" 2>&1 ;;
    *) echo "unknown method: $m" >&2; exit 1 ;;
  esac
  echo "$ID predict $m $(echo "$(now) - $start" | bc)" >> logs/time.txt
  case $m in
    WholeHistory*)
      "$B/project10_evaluate" --input "$m" "$ID" "$DIR/$file" --name "${name}_$ID" >> "$LOG" 2>&1
      cp -n "runs/comparisons/${name}_$ID/series_0001_mse.csv" "$DIR/${name}_mse.csv" ;;
    *) printf '%s\n%s\n' "$ID" "$m" | "$B/project10_evaluate" >> "$LOG" 2>&1 ;;
  esac
  shasum -a 256 "$DIR/$file" >> logs/prediction_sha256.txt
  rm "$DIR/$file"  # 約350MBの予測CSV。ハッシュを記録し、MSEを出したあとで消す（このrunの中で作ったものだけ）
done
echo "$PHASE $ID $TRIAL $SEED $RD $PERIOD $GROWTH $METHODS" >> logs/done.txt
