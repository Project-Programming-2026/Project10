#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
record=$(cd "$(dirname "$0")" && pwd)
repo=$(git -C "$record" rev-parse --show-toplevel)
build=$(cd "${1:?ビルド先を指定してください}" && pwd)
work=${2:?新しい再実行先の絶対パスを指定してください}
[[ "$work" = /* ]] || { echo '再実行先には絶対パスを指定してください。' >&2; exit 1; }
mkdir "$work"
cd "$work"
(cd "$record"; shasum -a 256 -c checksums.sha256) > record-hashes.log
cmake -E tar xf "$record/evidence.zip"
shasum -a 256 -c hashes.sha256 > snapshot-hashes.log
set --
if [[ "$(uname -s)" == Darwin ]]; then set -- -arch x86_64; fi
c++ "$@" -std=c++17 -I"$repo/include" -I"$repo/third_party" "$record/verify.cpp" \
  "$build/libproject10_core.a" -o verify
./verify "$work" > snapshot-summary.csv

# 元の差分を保存した起点へ適用し、当時の2版と生成器をそれぞれ構築する。
git -C "$repo" archive --format=tar -o "$work/base.tar" 9ab12b7c64935740fd7ee300e5c308b6fff0ba0b
for kind in ranknet generator; do
  mkdir "$kind-source"
  tar xf base.tar -C "$kind-source"
  git -C "$kind-source" init -q
  git -C "$kind-source" apply "$work/source/$kind.patch"
  set --
  if [[ "$(uname -s)" == Darwin ]]; then set -- -DCMAKE_OSX_ARCHITECTURES=x86_64; fi
  cmake -S "$kind-source" -B "$kind-build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF "$@"
done
cmake --build ranknet-build --target project10_ranknet --parallel 4
cmake --build generator-build --target project10 --parallel 4
mkdir -p replay/generation/configs replay/skill/runs replay/evaluation/runs
for group in 0 1 2; do
  training=$((1300 + 10 * group))
  for trial in 0 1 2 3 4 5 6 7 8; do
    id=$((training + trial))
    name=run_$id
    mkdir -p "replay/generation/configs/$name" "replay/skill/runs/$name" "replay/evaluation/runs/$name"
    cp "inputs/$name/config.json" "replay/generation/configs/$name/config.json"
    (cd replay/generation; "$work/generator-build/project10" <<< "$id") > "generate_$id.log"
    for file in config.json players.csv matches.csv conditions.csv latent_parameters.csv ground_truth_positive.csv ground_truth_negative.csv; do
      cmp "inputs/$name/$file" "replay/generation/runs/$name/$file"
    done
    cp "estimator/$name/config.json" "replay/skill/runs/$name/config.json"
    for file in players.csv matches.csv conditions.csv; do
      cp "replay/generation/runs/$name/$file" "replay/skill/runs/$name/$file"
    done
    for file in config.json players.csv ground_truth_positive.csv ground_truth_negative.csv; do
      cp "replay/generation/runs/$name/$file" "replay/evaluation/runs/$name/$file"
    done
  done
  set --
  if [[ "$group" == 2 ]]; then set -- --side; fi
  for variant in basic enhanced; do
    (cd replay/skill; "$work/ranknet-build/project10_ranknet" fit "$variant" "$@" <<< "$training")
  done
  (cd replay/skill; "$build/project10_neuralskill" fit neural "$@" <<< "$training")
  for trial in 1 2 3 4 5 6 7 8; do
    id=$((training + trial))
    for variant in basic enhanced; do
      (cd replay/skill; "$work/ranknet-build/project10_ranknet" predict "runs/run_$training/ranknet_$variant.json" <<< "$id")
    done
    (cd replay/skill; "$build/project10_neuralskill" predict "runs/run_$training/neuralskill_neural.json" <<< "$id")
    cmp "replay/skill/runs/run_$id/ranknet_enhanced.csv" "replay/skill/runs/run_$id/neuralskill_neural.csv"
    (cd replay/evaluation; "$build/project10_evaluate" \
      --input RankNet "$id" "../skill/runs/run_$id/ranknet_basic.csv" \
      --input RankNetEnhanced "$id" "../skill/runs/run_$id/ranknet_enhanced.csv" \
      --input NeuralSkillV2 "$id" "../skill/runs/run_$id/neuralskill_neural.csv" --name "ranknet_$id")
  done
done
shasum -a 256 -c full-predictions.sha256 > replay-hashes.log
./verify "$work" "$work/replay" > replay-summary.csv
cmp snapshot-summary.csv replay-summary.csv
cat replay-summary.csv
