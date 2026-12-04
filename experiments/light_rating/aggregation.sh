#!/bin/bash
# 対戦相手ごとの集計（同じ相手との試合を対戦数と勝数にまとめる）を入れた全履歴推定を測る。
# 集計は推定値を変えず（足し算の順序による丸め誤差を除く）、計算量だけを変える。そこで次を測る。
#   1. 精度：各人200試合の確認用10試行（プロビット・ロジスティック）と各人1,000試合の5試行で、
#      全履歴推定（更新3回・全試合）を、Glicko・全履歴推定の固定ラグ（直近10時点）と比べる
#   2. 計算時間：同じ試行で、評価時点ごとの推定の時間を、集計を入れる前の版（1試合ずつ持つ）と比べる
#   3. 正式なCLIと評価器：プロビットの試行1で、全履歴推定（更新3回）のMSEが比較用プログラムと一致するか
# 使い方：aggregation.sh スキルマッチのCLI（リポジトリ直下で、build.shのあとに実行する）
# 作業先は runs/comparisons/light_rating/aggregation/（common.sh）。既にあれば上書きせずに止まる。
# 時間を測るため、推定は1つずつ順に実行する。履歴の作成だけを並列にする。
set -euo pipefail
source "$(dirname "$0")/common.sh"
SKILL=$1
WORK=$OUT/aggregation
NEW=$ROOT/build/light_rating/ep_compare
# 集計を入れる直前のコミット（--sweeps・--windowを追加した版）
PER_GAME_COMMIT=edeb7fc2a8e07665477c435e491a86a28d7f67ec
PER_GAME=$ROOT/build/light_rating/per_game
refuse_existing "$WORK"
mkdir -p "$WORK/results"

# 集計前の版の比較用プログラムを作る。既に展開済みなら同じコミットかを確かめて使う。
if [ -e "$PER_GAME" ]; then
  [ "$(cat "$PER_GAME/COMMIT" 2>/dev/null)" = "$PER_GAME_COMMIT" ] || {
    echo "別の版が残っています。確認して移動してから実行してください: $PER_GAME" >&2; exit 1; }
else
  mkdir -p "$PER_GAME/src"
  git -C "$ROOT" archive "$PER_GAME_COMMIT" | tar -x -C "$PER_GAME/src"
  echo "$PER_GAME_COMMIT" > "$PER_GAME/COMMIT"
fi
cmake -S "$PER_GAME/src" -B "$PER_GAME/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF > /dev/null
cmake --build "$PER_GAME/build" --target project10_core > /dev/null
c++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -I"$PER_GAME/src/include" -I"$PER_GAME/src/third_party" \
  "$HERE/ep_compare.cpp" "$PER_GAME/build/libproject10_core.a" -o "$PER_GAME/ep_compare"

# 履歴を1つ作る：make_history 作業先 runID シードの基数 テンプレート 各人の試合数 初期RD rd_growth
# history.sh・scaling.shと同じ手順・設定で、PR #41のスキルマッチの対戦を histories/シードの基数.csv に保存する。
make_history() {
  local dir=$1 id=$2 seed=$3 template=$4 games=$5 rd=$6 growth=$7 name
  name=$(printf 'run_%04d' "$id")
  mkdir -p "$dir/configs/$name" "$dir/logs" "$dir/histories"
  sed -e "s/@RUN_ID@/$id/" -e "s/@SEED_ABILITY@/$((seed + 1))/" -e "s/@SEED_MATCHING@/$((seed + 2))/" \
    -e "s/@SEED_RESULT@/$((seed + 3))/" -e "s/@INITIAL_RD@/$rd/" -e "s/@PERIOD@/10/" -e "s/@RD_GROWTH@/$growth/" \
    -e "s/\"matches_per_player\": 200,/\"matches_per_player\": $games,/" "$template" > "$dir/configs/$name/config.json"
  grep -q "\"matches_per_player\": $games," "$dir/configs/$name/config.json"
  (cd "$dir" && echo "$id" | "$B/project10" > "logs/$id.log" 2>&1 &&
    printf '%s\nGlicko2\nskill_matches.csv\ny\n' "$id" | "$SKILL" >> "logs/$id.log" 2>&1)
  cp -n "$dir/runs/$name/skill_matches.csv" "$dir/histories/$seed.csv"
}

# 確認用（各人200試合、シード2026120200+10×試行）と長い履歴（各人1,000試合、シード2026112500+10×試行）。
# 設定は元の実験と同じ：確認用は初期RD 350・rd_growth 0、長い履歴はscaling.shと同じ初期RD 250・rd_growth 5。
sed -e 's/"model": "probit_1d",/"model": "logistic_1d",/' \
  -e 's/"performance_std": 1.0,/"logistic_scale": 0.7796968012336761,/' \
  "$HERE/config.template.json" > "$WORK/logistic_template.json"
grep -q '"logistic_scale"' "$WORK/logistic_template.json"
for t in $(seq 1 10); do
  make_history "$WORK/probit" $((4020 + t)) $((2026120200 + 10 * t)) "$HERE/config.template.json" 200 350 0 &
  make_history "$WORK/logistic" $((4020 + t)) $((2026120200 + 10 * t)) "$WORK/logistic_template.json" 200 350 0 &
done
wait
for t in $(seq 1 5); do
  make_history "$WORK/long" $((6000 + t)) $((2026112500 + 10 * t)) "$HERE/config.template.json" 1000 250 5 &
done
wait
# 並列に作った履歴がそろったかを確かめる（バックグラウンドの失敗はset -eで止まらないため）。
for set in probit:10 logistic:10 long:5; do
  count=$(find "$WORK/${set%%:*}/histories" -name '*.csv' | wc -l)
  [ "$count" -eq "${set##*:}" ] || { echo "履歴の作成に失敗しました: ${set%%:*}" >&2; exit 1; }
done
(cd "$WORK" && shasum -a 256 probit/histories/*.csv logistic/histories/*.csv long/histories/*.csv) \
  > "$WORK/results/histories_sha256.txt"

# 1. 各人200試合。列：生成モデル、試行、版、手法、window、幅、sweeps、20時点の平均MSE、次の時点の平均対数尤度、推定の秒
echo "model,trial,build,method,window,width,sweeps,mse,log_likelihood,seconds" > "$WORK/results/short.csv"
for model in probit logistic; do
  for t in $(seq 1 10); do
    run=$WORK/$model/runs/run_$((4020 + t)); history=$WORK/$model/histories/$((2026120200 + 10 * t)).csv
    for spec in Glicko:250:5 LogitMAP:10:210:3 LogitMAP:0:210:3; do
      "$NEW" "$run" --matches "$history" "$spec" | sed "s/^/$model,$t,current,/" >> "$WORK/results/short.csv"
    done
    for spec in LogitMAP:10:210:3 LogitMAP:0:210:3; do
      "$PER_GAME/ep_compare" "$run" --matches "$history" "$spec" | sed "s/^/$model,$t,per_game,/" \
        >> "$WORK/results/short.csv"
    done
  done
done

# 2. 各人1,000試合。評価時点ごとのMSEと推定の秒。Glickoは長い履歴で最良だったrd_growth 0と、200試合で選んだ5の両方
echo "trial,build,method,window,width,sweeps,matches_per_player,mse,seconds" > "$WORK/results/long_curves.csv"
for t in $(seq 1 5); do
  run=$WORK/long/runs/run_$((6000 + t)); history=$WORK/long/histories/$((2026112500 + 10 * t)).csv
  for spec in Glicko:250:0 Glicko:250:5 LogitMAP:10:210:3 LogitMAP:0:210:3; do
    "$NEW" "$run" --matches "$history" --curve "$spec" | grep '^curve,' | sed "s/^curve,/$t,current,/" \
      >> "$WORK/results/long_curves.csv"
  done
  for spec in LogitMAP:10:210:3 LogitMAP:0:210:3; do
    "$PER_GAME/ep_compare" "$run" --matches "$history" --curve "$spec" | grep '^curve,' | sed "s/^curve,/$t,per_game,/" \
      >> "$WORK/results/long_curves.csv"
  done
done

# 3. 正式なCLIと評価器。runを写し、生成器のランダムな対戦をスキルマッチの対戦へ意図して置き換える。
mkdir -p "$WORK/cli_check/runs"
cp -R "$WORK/probit/runs/run_4021" "$WORK/cli_check/runs/"
cp -f "$WORK/probit/histories/2026120210.csv" "$WORK/cli_check/runs/run_4021/matches.csv"
(cd "$WORK/cli_check" &&
  "$B/project10_whole_history" 4021 210 whole_history3.csv --sweeps 3 > cli.log 2>&1 &&
  "$B/project10_evaluate" --input WholeHistory3 4021 runs/run_4021/whole_history3.csv --name whole_history3_4021 \
    >> cli.log 2>&1 &&
  shasum -a 256 runs/run_4021/whole_history3.csv > prediction_sha256.txt &&
  rm runs/run_4021/whole_history3.csv)  # 約350MBの予測CSV。ハッシュを記録し、MSEを出したあとで消す
cp -n "$WORK/cli_check/runs/comparisons/whole_history3_4021/series_0001_mse.csv" "$WORK/results/cli_mse.csv"
