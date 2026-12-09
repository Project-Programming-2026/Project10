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
| `marginals.csv` | `run_id,matches_per_player,player_id,mean,variance`。評価時点ごとの全選手の推定平均と分散。 |
| `manifest.json` | ビルド時の Git SHA と作業差分の有無、入力 SHA-256、学習元、引数、先手モード、所要秒数と行数。 |

成功時に run ロック下の一時ディレクトリから公開します。採点用ディレクトリで既存の `project10_evaluate --name ans-mse --input Adaptive 31 <predictions.csvの絶対パス>` を実行すると条件付き MSE が出ます。`--ranking` で順位距離を求める場合は別の出力名を使います。

## 過去の集団から個人初期分散を決める

Notion 仕様書 4.3 節の案の実装です。独立した学習runの推定周辺分布から、新しい集団の個人初期分散 $V_0$ を決めます。初期平均は全員0のままです。評価中に $V_0$ を推定し直したり、レートを特定の分布に合わせたりはしません。

$$
T=\frac1N\sum_i(m_i^2+v_i),\qquad V_0=\min\bigl(4,\max(1,(1-\alpha)\cdot 2+\alpha T)\bigr),\qquad \alpha\in\{0,0.25,0.5\}
$$

まず学習runを再生して `marginals.csv` を作り、評価runの再生時にその出力ディレクトリ、使う時点（1人当たりの試合数）、$\alpha$ を指定します。学習runを run 32 とする場合は次のとおりです。

```sh
printf '32\n' | "$bin/project10_integrated" predict adaptive runs/run_0030/neuralskill_probit.json
printf '31\n' | "$bin/project10_integrated" predict adaptive runs/run_0030/neuralskill_probit.json \
  --prior-reference runs/run_0032/integrated_adaptive --prior-checkpoint 200 --prior-alpha 0.25
```

出力先は `integrated_<profile>_prior_<alpha>/` です。参照側の `manifest.json` が正常終了の記録であること、run ID が評価runと異なること、傾きが評価と一致すること（同じ尺度）を確かめます。指定した時点には全選手が1行ずつ必要です。ヒストグラムなど別の形式のCSVは読みません。評価側の `manifest.json` の `prior` に、参照元の run ID・プロファイル・時点・人数・$T$・$\alpha$・$V_0$ と、参照ファイルの SHA-256 を記録します。

$\alpha$ を選ぶときは、開発用runを $\alpha=0$、0.25、0.5 で1回ずつ再生し、各 `online.csv` から求めた試合前 Log Loss の平均を `chooseAlpha`（[integrated_prior.hpp](../include/project10/ratings/integrated_prior.hpp)）に渡します。`chooseAlpha` は Log Loss が最小の $\alpha$ を返し、同値なら小さい $\alpha$ を返します。Log Loss の集計はこの CLI では行いません。最終評価用のデータで $\alpha$ を選び直さないでください。

NeuralSkill の学習runでは、その学習モデルを使った再生ができません（学習runと評価runを分けるため）。学習値の傾きを使う場合、参照分布を作る学習runは NeuralSkill の学習runとも別にします。上の例の時点 200 は説明用の値です。どの時点を使うかはまだ決まっていません。

## 担当コードの接続とテスト

- モデル担当は `integrated.hpp` の `IntegratedRating` を実装します。ID は0始まりで、`z=+1` は A が先手です。平均は正規化レート単位、分散はその二乗単位です。互換用の個人遷移分散は `observe` 時に加えます。
- 共通の選手型は `include/project10/player.hpp` の `project10::Player` です。モデルのコンストラクタでは `makePlayers(num_players, cfg.initial_player_variance)` で初期化し、`players_[id].id == id` を保ちます。更新時は各要素の平均と分散を書き換えます。`player(id)` と `side()` は引き続き `Marginal` を値で返します。
- マッチングでは `rating.players()` の戻り値を `const std::vector<project10::Player>&` で受け取ります。レーティングが保持する配列に直接アクセスでき、次の `observe` 後には同じ参照から更新後の値を読めます。
- CMake の `project10_integrated_rating` を再生 CLI と閉ループ CLI から共有します。`tests/integrated_rating_tests.cpp` を配置して再構成すると実モデルの単体テストが登録されます。本番ターゲットを有効にすると、再生と既存の評価 CLI への接続テストも登録されます。
- Fisher scoring と探索付きマッチングはそれぞれ `PROJECT10_ENABLE_INTEGRATED_SIDE` と `PROJECT10_ENABLE_INTEGRATED_MATCHING` で有効化します。Fisher を有効にしたモデルには `PROJECT10_INTEGRATED_HAS_SIDE` が定義されます。対応する本体とテストのファイル名は `cmake/IntegratedRating.cmake` に記載しています。追加診断、RankNet と非線形曲線は後続の担当作業です。参照分布による個人初期分散は前節のとおりです。

モデルが揃う前は既定設定でビルドし、`ctest --test-dir build/integrated --output-on-failure` を実行します。Fake 実行ファイルはビルド先の `tests/` に置き、`test-work/integrated_cli_fake/` でだけ再生できます。Fake の manifest に `test_fake` を記録します。
