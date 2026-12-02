# RankNet採用根拠の実験記録

2026年11月25日に実行した基礎版・改良版の比較を、元のファイルから2026年12月2日に保存した。
学習3 runと、条件ごとに学習に使わない8 run、計24 runの評価を対象とする。
200試合時点の平均MSEを3条件で等しく重み付けすると、改良版は基礎版より7.894734%低い。
先手有利ありでは9.202603%高く、条件ごとに結果が異なる。従来のガウス分布版NeuralSkillとの優劣はこの実験では判断しない。

## ファイルとコード版

| ファイル | 内容 |
| --- | --- |
| [record.json](record.json) | 起点コミット、ソース差分のSHA-256、学習条件、アーカイブのハッシュ |
| [runs.csv](runs.csv) | 全27 runの役割・人数・試合数と、能力・組合せ・勝敗・先後の全シード |
| [trial-results.csv](trial-results.csv) | 全24試行×20評価点のMSEと、試合前の全期間Log Loss |
| [summary.csv](summary.csv) | 200試合時点の各条件8試行の平均MSE |
| [evidence.zip](evidence.zip) | 入力、モデル、200試合時点の予測、評価CSV、実行記録、ソース差分の保存物 |
| [reproduce.sh](reproduce.sh)・[verify.cpp](verify.cpp) | 再生成・再学習・再予測と、共通評価器による照合 |
| [verification.json](verification.json)・[checksums.sha256](checksums.sha256) | 再実行の条件と確認結果、保存ファイルのハッシュ |

当時のRankNetは未コミットだったため、コミットIDだけで実装済みとは扱わない。
実際のコード版は起点 `9ab12b7c64935740fd7ee300e5c308b6fff0ba0b` と、アーカイブ内の `source/ranknet.patch` の組で特定する。
生成器は `b456f57a2d58be64dd77287cac5ff8c710b653e1`。同じ起点から復元できる `source/generator.patch` も保存した。
これらは当時のコードの保存物であり、現在のCLIへ基礎版の選択肢を追加する変更ではない。

## 条件と対応

| 条件 | 学習run | 評価run | 生成モデル・先手効果 |
| --- | --- | --- | --- |
| probit_s0 | 1300 | 1301〜1308 | probit_1d、効果0 |
| logistic_s0 | 1310 | 1311〜1318 | logistic_1d、効果0 |
| probit_s1 | 1320 | 1321〜1328 | probit_1d、効果1、両版で先後を使用 |

能力は平均0・標準偏差1の正規分布、組合せはuniform_randomとする。
プロビットのperformance_stdは1、ロジスティックのlogistic_scaleは0.7796968012336761。
学習は360人・各140試合、評価は120人・各200試合で、10試合ごとに全ペアを評価した。
各条件の第t試行の能力シードは `2026112701+19*t`、組合せ・勝敗・先後のシードはその順に+1、+2、+3とする。学習はt=0、評価はt=1〜8。
同じtでは3条件でシードを共通にした。能力の真値と正解勝率は生成・評価先に置き、学習・予測には渡さない。
ネットワークは37重み、tanh隠れ層6ユニット、30エポック、バッチ128、乱数シード20261125。
初期値・Adam・学習率・正則化は `record.json` に記録した。

MSEは各評価点の全 `i<j` の二乗誤差を先後それぞれで平均し、先後を等しい重みで平均する。
S0の予測は先後を使わず、同じ予測を効果0の両側の正解へ照合する。
選択に用いた値は200試合時点のMSEであり、全期間Log Lossとは分ける。

アーカイブ内の `inputs/run_ID/` は元の設定・選手ID・対戦履歴・先後・潜在能力・正解勝率を保持する。
`estimator/run_ID/config.json` は推定器用の設定、`models/` は元の6モデル、`predictions/` は200試合時点だけを抽出した予測である。
`evaluation/run_ID/series_0001_mse.csv` は基礎版、`series_0002_mse.csv` は改良版の全20評価点に対応する。
`logs/` は予測・評価の実行記録、`hashes.sha256` は各保存物、`full-predictions.sha256` は抽出前の全評価点の予測を検査する。
大きな全期間予測は再生成先に保存し、Gitには採用根拠を直接照合できる200試合時点の予測を含む約17 MBのアーカイブを置く。
CSV・JSON・アーカイブは元の実験から抽出・集計した生成物であり、レビューではソース差分と再現手順から先に確認する。

## 再現手順

元の実行ファイルはmacOS上のx86_64版AppleClang 16.0.0で作られていた。ホストのarm64表記とは区別する。
以下はmacOS、Bash、Git、CMake、Ninja、AppleClang、shasumを使う。別の標準ライブラリでの乱数列の一致は未確認。
起点コミットを含むGit履歴が必要になる。リポジトリ直下で実行し、再実行先は存在しないディレクトリを指定する。

```sh
cmake -S . -B build/ranknet-repro -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=OFF -DCMAKE_OSX_ARCHITECTURES=x86_64
cmake --build build/ranknet-repro --target project10_neuralskill project10_evaluate --parallel 4
bash experiments/neuralskill-ranknet-20261125/reproduce.sh build/ranknet-repro "$PWD/build/ranknet-replay-20261202"
```

スクリプトは保存物を検査し、元の差分から生成器と両版をReleaseビルドする。
27 runを再生成して元の入力と比較し、両版と現在の統合版を再学習して、24 runの全20評価点を再予測・再評価する。
元の6モデルと統合版の3モデル、予測から再計算したMSEは絶対誤差 `1e-12` で照合し、全期間予測は元のSHA-256とも比較する。
再実行先の `replay/skill/` に入力・モデル・予測、`replay/evaluation/runs/comparisons/ranknet_ID/` に3手法のMSEとmanifestを保存する。
`snapshot-summary.csv` と `replay-summary.csv` が保存物と再実行の集計結果、`snapshot-hashes.log` と `replay-hashes.log` がハッシュの照合記録になる。
既存の正式なrunと保存物は上書きしない。

## 確認した結果

2026年12月2日、積分修正を取り込んだ `4149797411b54c3c07f795b4e7c3dcf2dfd7815f` のDebugビルドで全工程を再実行した。
27 runの入力189ファイルが元の内容と一致し、元の両版の全期間予測48ファイルのSHA-256も一致した。
元の6モデルと統合版の3モデル、24試行×20評価点×3手法のMSEを絶対誤差 `1e-12` 以内で照合した。
統合版の予測24ファイルは改良版とバイト単位でも一致した。CTest全40件も成功した。
再実行条件・集計値・確認件数は `verification.json` に保存した。
