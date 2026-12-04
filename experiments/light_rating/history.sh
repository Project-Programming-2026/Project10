#!/bin/bash
# plan.sh historiesの1行を実行し、試行ごとの対戦履歴を 作業ディレクトリ/histories/シードの基数.csv に保存する。
# 正式な生成器でrunを作り、PR #41のスキルマッチ（Glicko-2のレート、更新期間あり）で対戦を組み直す。
# 使い方：history.sh 作業ディレクトリ名（work・ep_probit・ep_logistic） スキルマッチのCLI history 履歴runID 試行 シードの基数
# 作業ディレクトリは runs/comparisons/light_rating/ の下（common.sh）。同じrun・設定・履歴があれば上書きせずに止まる。
# スキルマッチのCLIはbuild.shがPR #41のコミットからビルドする。環境変数TEMPLATEで設定のテンプレートを差し替えられる。
set -euo pipefail
source "$(dirname "$0")/common.sh"
WORK=$(work_dir "$1"); SKILL=$2; shift 2; ID=$2; SEED=$4
NAME=$(printf 'run_%04d' "$ID")
mkdir -p "$WORK/configs" "$WORK/runs" "$WORK/logs" "$WORK/histories"
cd "$WORK"
refuse_existing "configs/$NAME" "runs/$NAME" "histories/$SEED.csv" "logs/$ID.log"
mkdir "configs/$NAME"
sed -e "s/@RUN_ID@/$ID/" -e "s/@SEED_ABILITY@/$((SEED + 1))/" -e "s/@SEED_MATCHING@/$((SEED + 2))/" \
  -e "s/@SEED_RESULT@/$((SEED + 3))/" -e "s/@INITIAL_RD@/350/" -e "s/@PERIOD@/10/" -e "s/@RD_GROWTH@/0/" \
  "${TEMPLATE:-$HERE/config.template.json}" > "configs/$NAME/config.json"
LOG=logs/$ID.log
echo "$ID" | "$B/project10" > "$LOG" 2>&1
# 入力：runID、組み方に使う手法、出力ファイル名、更新期間を使うか
printf '%s\nGlicko2\nskill_matches.csv\ny\n' "$ID" | "$SKILL" >> "$LOG" 2>&1
cp -n "runs/$NAME/skill_matches.csv" "histories/$SEED.csv"
shasum -a 256 "histories/$SEED.csv" >> logs/history_sha256.txt
