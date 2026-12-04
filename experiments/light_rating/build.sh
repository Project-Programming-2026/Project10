#!/bin/bash
# 実験用プログラムをビルドする。リポジトリ直下で実行する。
# 正式なCLIはReleaseで build/release に、PR #41のスキルマッチのCLIと計時用のbenchは build/light_rating に置く。
set -euo pipefail
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/release
OUT=build/light_rating  # ビルド領域（Gitの対象外）
# 対戦の組み方はチームメイトのPR #41（feat/skill_matching）のこのコミットで固定する。
SKILL_COMMIT=a4047657dbf96e168cf49b1b1e2add73b4e60e73
git cat-file -e "$SKILL_COMMIT^{commit}" 2>/dev/null || git fetch origin "pull/41/head"
# 既に展開済みなら同じコミットかを確かめて使い、違えば消さずに止まる。
if [ -e "$OUT/pr41" ]; then
  [ "$(cat "$OUT/pr41/COMMIT" 2>/dev/null)" = "$SKILL_COMMIT" ] || {
    echo "別の版のPR #41が残っています。確認して移動してから実行してください: $OUT/pr41" >&2; exit 1; }
else
  mkdir -p "$OUT/pr41/src"
  git archive "$SKILL_COMMIT" | tar -x -C "$OUT/pr41/src"
  echo "$SKILL_COMMIT" > "$OUT/pr41/COMMIT"
fi
cmake -S "$OUT/pr41/src" -B "$OUT/pr41/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build "$OUT/pr41/build" --target project10_skill_matching
c++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Iinclude -Ithird_party \
  experiments/light_rating/bench.cpp build/release/libproject10_core.a -o "$OUT/bench"
c++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Iinclude -Ithird_party \
  experiments/light_rating/diagnose.cpp build/release/libproject10_core.a -o "$OUT/diagnose"
c++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Iinclude -Ithird_party \
  experiments/light_rating/ep_compare.cpp build/release/libproject10_core.a -o "$OUT/ep_compare"
