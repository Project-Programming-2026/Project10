# 統合レーティングの実験基盤

会議での承認前に作った v1.0 案の実装です。本番 CLI を使うには共同ベイズ更新の接続が必要です。[Notion 仕様書](https://app.notion.com/p/42b751d0ef6d81c99549d59c495e0554)

## ビルドと入力の準備

`src/ratings/integrated.cpp` が揃ったら、Git チェックアウトで本番ターゲットを構成します。

```sh
cmake -S . -B build/integrated -G Ninja -DCMAKE_BUILD_TYPE=Release -DPROJECT10_ENABLE_INTEGRATED=ON
cmake --build build/integrated
```

推定用と採点用に別の作業ディレクトリを用意します。学習用を run 30、評価用を run 31 とする場合、推定用の両 run には `players.csv`、`matches.csv`、`conditions.csv` と推定に必要な設定だけを配置します。`config.json` に run ID、人数、対戦数、更新期間、評価間隔、`comparison.scenario`（S0 または S1）、`files.players` と `files.matches` を残してください。先手効果付き TrueSkill と NeuralSkill も同じ設定で動かせるよう、`files.predictions.TrueSkill` を `"trueskill.csv"` にします。

採点用には評価用の入力と、`ground_truth_positive.csv`、`ground_truth_negative.csv`、順位評価用の `latent_parameters.csv` を置きます。生成した先手有利幅やシードを含む元設定は生成側で保管します。推定用の設定からは生成用の項目を除いてください。同じ条件で手法を比較するときは両作業先の入力 CSV の SHA-256 を照合します。学習用の独立集団 `s=0` は開発・評価の集団と分け、run ID に加えて生成記録の集団 ID と能力シードを照合します。

推定用ディレクトリで次を実行します。`$bin` はビルド先の絶対パスです。

```sh
printf '30\n' | "$bin/project10_neuralskill" fit probit --side
printf '31\n' | "$bin/project10_integrated" predict adaptive runs/run_0030/neuralskill_probit.json
```

| プロファイル | 傾き | 先手平均、分散 | 個人の遷移分散 |
| --- | --- | --- | --- |
| `reference-compat` | 学習値 | 学習値、0 | 0.0002 |
| `fixed` | 学習値 | 学習値、0 | 0 |
| `adaptive` | 学習値 | 学習値、0.5 | 0 |
| `zero-start` | 学習値 | 0、0.5 | 0 |
| `cold` | 1 | 0、0.5 | 0 |
| `cold-compat` | 1 | 0、0.5 | 0.0002 |
| `hidden` | 学習値 | 0、0 | 0 |

`cold` と `cold-compat` はモデル引数を省きます。学習値を使う場合は別集団で学習したバージョン1のプロビット JSON を指定します。Hidden は `conditions.csv` を読みません。

## 出力

| `runs/run_XXXX/integrated_<profile>/` | 内容 |
| --- | --- |
| `predictions.csv` | 評価時点ごとの全ペア。Hidden は既存5列、先後ありは `z` 付き6列。 |
| `online.csv` | `run_id,match_id,player_a,player_b,z,p_a,log_p_a,log_p_b`。Hidden の `z` は0。 |
| `side.csv` | `run_id,matches_seen,mean,variance`。累積試合数と先手効果。 |
| `manifest.json` | ビルド時の Git SHA と作業差分の有無、入力 SHA-256、学習元、引数、先手モード、所要秒数と行数。 |

成功時に run ロック下の一時ディレクトリから公開します。採点用ディレクトリで既存の `project10_evaluate --name ans-mse --input Adaptive 31 <predictions.csvの絶対パス>` を実行すると条件付き MSE が出ます。`--ranking` で順位距離を求める場合は別の出力名を使います。

## 担当コードの接続とテスト

- モデル担当は `integrated.hpp` の `IntegratedRating` を実装します。ID は0始まりで、`z=+1` は A が先手です。平均は正規化レート単位、分散はその二乗単位です。互換用の個人遷移分散は `observe` 時に加えます。
- CMake の `project10_integrated_rating` を再生 CLI と閉ループ CLI から共有します。`tests/integrated_rating_tests.cpp` を配置して再構成すると実モデルの単体テストが登録されます。本番ターゲットを有効にすると、再生と既存の評価 CLI への接続テストも登録されます。
- Fisher scoring と探索付きマッチングはそれぞれ `PROJECT10_ENABLE_INTEGRATED_SIDE` と `PROJECT10_ENABLE_INTEGRATED_MATCHING` で有効化します。Fisher を有効にしたモデルには `PROJECT10_INTEGRATED_HAS_SIDE` が定義されます。対応する本体とテストのファイル名は `cmake/IntegratedRating.cmake` に記載しています。参照分布、追加診断、RankNet と非線形曲線は後続の担当作業です。

モデルが揃う前は既定設定でビルドし、`ctest --test-dir build/integrated --output-on-failure` を実行します。Fake 実行ファイルはビルド先の `tests/` に置き、`test-work/integrated_cli_fake/` でだけ再生できます。Fake の manifest に `test_fake` を記録します。

## 先後平均の評価とシード集計

採点用の run 31 に両先後の真値と潜在能力を置き、推定結果への絶対パスを渡します。`$pred` は推定側の `integrated_adaptive/` の絶対パスです。

```sh
"$bin/project10_integrated_evaluate" run adaptive-31 31 "$pred/predictions.csv" --online "$pred/online.csv" signed
"$bin/project10_integrated_evaluate" paired adaptive-vs-fixed adaptive-mse.csv fixed-mse.csv
```

`run` は条件付き MSE、先後を等重みで平均した勝率の MSE、先後を無視する手法の理論下限を出します。理論下限は条件付き MSE とは別の項目です。順位評価の分母が0の場合は欠測理由を記録します。`--online` を指定すると試合 ID で勝敗を照合し、対数確率をクリップせずに Log Loss と Brier Score を計算します。試合前ログを指定する場合は6列の予測に `signed`、5列の予測に `hidden` を使います。`signed` では採点用 run の `matches.csv` と `conditions.csv` が必要です。予測 CSV だけを持つ既存手法は `--online` を省けます。

`paired` の2入力は `seed,value` の CSV です。同じ指標、評価時点、実験条件の値を同じシードで揃えます。候補値から基準値を引き、対応差、平均、標本標準偏差、差が負の組数、参考95% t区間を出します。1組の場合の標準偏差と区間は欠測です。区間は対応差の標本標準偏差を使い、t分布の97.5%点を密度の数値積分で求めます。[NIST の t 分布表](https://itl.nist.gov/div898/handbook/eda/section3/eda3672.htm)

各結果は `runs/comparisons/<name>/summary.json` に保存します。同じ出力名がある場合はエラーになります。評価 CLI はレーティング本体が未接続の構成でもビルドできます。
