# 統合レーティングの実験基盤

12月4日の会議で承認予定の v1.0 案に基づき、固定履歴の再生、CSV 出力、評価を実装しました。本番 CLI を使うには共同ベイズ更新の接続が必要です。[Notion 仕様書](https://app.notion.com/p/42b751d0ef6d81c99549d59c495e0554)

## ビルドと実行

`src/ratings/integrated.cpp` にモデル本体が揃ったら、Git チェックアウトから本番ターゲットを構成します。例では学習用 run 30 と評価用 run 31 に、それぞれ先後付きの履歴を用意します。

```sh
cmake -S . -B build/integrated -G Ninja -DCMAKE_BUILD_TYPE=Release -DPROJECT10_ENABLE_INTEGRATED=ON
cmake --build build/integrated --target project10_neuralskill project10_integrated project10_evaluate
printf '30\n' | build/integrated/project10_neuralskill fit probit --side
printf '31\n' | build/integrated/project10_integrated predict adaptive runs/run_0030/neuralskill_probit.json
build/integrated/project10_evaluate --name ans-mse --input Adaptive 31 runs/run_0031/integrated_adaptive/predictions.csv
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

`cold` と `cold-compat` はモデル引数を省きます。学習値を使うプロファイルには別 run で `fit probit --side` が出力したバージョン1の JSON が必要です。ロジスティック、非線形曲線、RankNet は入力時にエラーになります。

## 入出力と評価

評価 run の `config.json`、`players.csv`、`matches.csv` を読みます。`hidden` 以外は `comparison` 設定（S0 または S1）と `conditions.csv` が必要です。試合 ID は既存の連番契約に従い、先後は試合 ID で結合します。真の能力・勝率は評価側だけで読みます。

| `runs/run_XXXX/integrated_<profile>/` の出力 | 内容 |
| --- | --- |
| `predictions.csv` | `run_id,matches_per_player,player_a,player_b,[z],predicted_p_a_wins`。全ペアを評価時点ごとに出し、Hidden では `z` 列を省く。 |
| `online.csv` | `run_id,match_id,player_a,player_b,z,p_a,log_p_a,log_p_b`。試合前の予測で、Hidden の `z` は0。 |
| `side.csv` | `run_id,matches_seen,mean,variance`。各評価時点の全体の累積試合数と先手効果。 |
| `manifest.json` | 構成時の Git SHA、引数、入力パスと SHA-256、モデルの学習 run、設定値、所要秒数、行数、成功状態。 |

出力は run のロック中に一時ディレクトリへ書き、成功時にまとめて公開します。失敗の詳細は標準エラーに出ます。別プロファイルや既存手法の出力は各自の保存先を使い、`project10_run --reuse-existing` は従来のファイルだけを検証します。ビルドを構成し直すと記録用の Git SHA が更新されます。実行時のハッシュ計算には構成時の CMake と、ビルド先の `integrated_hashes.cmake` を使います。

既存の `project10_evaluate --input` で条件付き MSE、`--ranking` で順位距離を求められます。順位の分母が0なら既存評価器が理由を返すので、集計時は欠測理由として記録します。`integrated_online.hpp` の `evaluateIntegratedOnline` は試合 ID で勝敗を結合します。Log Loss の計算には保存済みの対数確率をそのまま使います。Brier は `(p_a - result_a)^2` の平均です。`evaluateIntegratedPairs` は両先後の真値を等重みで平均し、6列の予測も同じように平均して MSE を求めます。先後無視の理論下限 `平均((p+ - p-)² / 4)` は別の値として返します。`summarizePairedMetrics` は同じシードで候補値から基準値を引き、差の平均、標本標準偏差、改善数を返します。1組の標準偏差は欠測です。

## 担当コードの接続とテスト

- モデル担当は `integrated.hpp` に合わせて `IntegratedRating` を実装します。ID は0始まり、`z=+1` はAが先手、`z=-1` はBが先手です。平均は正規化レート単位、分散はその二乗単位です。`predict` は状態を読むだけで、`observe` が結果を1回反映します。互換用の遷移分散は更新時に加えます。
- 先手推定担当は Fisher scoring を別ソースに置き、モデル担当と状態の接続を調整します。マッチング担当は固定履歴を共通形式で渡します。探索付き対戦選択、参照分布による初期分散、追加診断、RankNet と非線形曲線の統合は後続作業です。
- `src/integrated_main.cpp` が再生と出力、`src/evaluation/integrated_online.cpp` が評価を担当します。承認後にプロファイル値、条件入力、モデル受入条件、実験シードと採択基準を仕様と照合します。実モデルでの手計算・既存手法との一致と、参考95% t区間を含む最終集計はモデル接続後に確認します。

更新本体を接続する前は `-DPROJECT10_ENABLE_INTEGRATED=OFF` で構成し、ビルド後に `ctest --test-dir build/integrated --output-on-failure` を実行します。`integrated_cli_fake` ではテスト専用ターゲットを使い、8人・各20試合の再生と異常系を検証します。`integrated_online_unit` では既知の値で評価を照合します。Fake の成果物はビルド先のテスト用ディレクトリに保存し、manifest に `test_fake` を記録します。
