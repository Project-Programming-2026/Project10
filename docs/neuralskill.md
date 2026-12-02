# NeuralSkillの実験用実装

1対1の勝敗を使い、選手ごとに実力の平均と標準偏差を推定する。
先後を使う場合は、試合前に分かる先後 `z=±1` を `conditions.csv` から読み込む。
潜在実力と真の勝率はデータ生成・評価用の別の作業先に置く。

## 勝率と更新

この節と次の比較表は従来のガウス実力分布を使うモデルを説明する。
新規の `fit neural` は後述の改良版RankNetを学習する。保存済みの従来モデルも予測に使用できる。

独立な2選手のガウス実力分布を用いる逐次推定は、[TrueSkill原論文](https://proceedings.neurips.cc/paper_files/paper/2006/file/f44ee263952e65b3610b8ba51229d1f9-Paper.pdf)の§2–3に基づく。
実力差を試合ノイズの標準偏差で尺度化した値に、先後を使う場合は学習した先手効果を足し、入力 `x` とする。
NeuralSkillは `Phi(a((1-b)x+b*tanh(x)))` を勝率曲線とし、`a>0`、`0<=b<=0.95` の範囲で学習する。
固定プロビットと固定ロジットも、同じ学習履歴から傾きと必要に応じて先手効果を推定する。
学習では対戦履歴を時系列順に処理し、勝敗を観測する直前の予測のLog Lossを小さくするよう座標探索を行う。
評価では保存した曲線を固定し、評価用の対戦履歴で選手の実力分布を逐次更新する。
予測とモーメントの計算には16点のGauss–Hermite求積を使う。

## 比較する版

| 版 | 勝率曲線 | 更新 |
| --- | --- | --- |
| v2-1 | NeuralSkill | 対戦者2人 |
| v2-2 | プロビット | 対戦者と、保持している直近の相手の最大4人 |
| v3 | NeuralSkill | 同じ局所伝播 |
| v4 | NeuralSkill | 局所伝播と試合ごとの重み |

局所伝播では、各選手が同時に1人の相手とだけ共分散を持つようにする。現在の対戦者と直近の相手の
実力差との共分散を使って、観測した勝敗をそれぞれの実力分布へ反映する。
更新後は今回の対戦者同士の共分散と、各選手の周辺分布を保持する。
時系列全体を平滑化する方法の例は [TrueSkill Through Time](https://proceedings.neurips.cc/paper_files/paper/2007/file/9f53d83ec0691550f7d2507d57f4f5a2-Paper.pdf) にある。

v4は試合前に定まる重み `w` を使い、観測した結果の尤度を `L^w` として更新する。
[一般化ベイズ更新](https://doi.org/10.1111/rssb.12158)に沿って、対数尤度が実力分布に及ぼす影響を変える。

## CLI

`project10_neuralskill fit <probit|logistic|neural> [--side]` は標準入力から学習run IDを読み、
モデルを `runs/run_XXXX/neuralskill_曲線名.json` に保存する。`neural` は改良版RankNetに固定する。
`project10_neuralskill predict <model.json> [--propagate|--weighted]` は評価run IDを読み、
既存の共通評価器に互換のCSVを保存する。
従来のガウス分布モデルでは `--propagate` が局所伝播、`--weighted` が局所伝播と重み付けを有効にする。
後者では全試合分の `weights.csv` を `match_id,weight` 形式で用意する。

## RankNetの統合

`project10_neuralskill fit neural` はTrueSkillの特徴を使う改良版RankNetを学習する。
RankNetのモデル型と関数は `neuralskillv2.hpp` に分ける。
このヘッダーは初期実装の `neuralskill.hpp` を読み込み、共通APIも利用できる。
計算処理は既存の `neuralskill.cpp` にまとめ、RankNet用のコンパイル対象を追加しない。
初期実装のCMakeLists.txtを変更せずにビルドできる。

[RankNet](https://www.microsoft.com/en-us/research/publication/learning-to-rank-using-gradient-descent/)は
2人の特徴を同じネットワークに入力し、出力スコアの差をシグモイドに入れてAの勝率を求める。
各選手の過去の勝率と試合数にTrueSkillの平均と標準偏差を加えて学習する。
特徴には各試合より前に観測した勝敗だけを使う。
隠れ層6ユニット・30エポック・128件のミニバッチという既存RankNetの学習条件は維持する。

```sh
project10_neuralskill fit neural
project10_neuralskill fit neural --side
project10_neuralskill predict runs/run_XXXX/neuralskill_neural.json
```

各コマンドは標準入力からrun IDを読む。学習時はそのrunに `neuralskill_neural.json` を保存する。
予測時は学習とは別のrunを指定し、そのrunに `neuralskill_neural.csv` を保存する。
`--side` を付けて学習したモデルでは、予測時も `conditions.csv` を読み、先後別の勝率を出力する。
既存のモデルと予測CSVは上書きしない。

新たに保存するRankNetモデルには `algorithm: "ranknet"` を記録する。
旧 `project10_ranknet` が保存した、この項目のない改良版モデルも読み込める。基礎版モデルは拒否する。
RankNetにはNeuralSkillの局所伝播・重み付けを適用せず、`--propagate` と `--weighted` はエラーにする。

採用は既存のRankNet比較に基づく。各条件8試行の200試合時点の平均MSEは次のとおり。
基礎版は勝率と試合数だけを入力し、改良版はTrueSkillの特徴も入力する。

| 条件 | 基礎版 | 改良版 |
| --- | ---: | ---: |
| プロビット生成・先手有利なし | 0.00268553 | 0.00220765 |
| ロジスティック生成・先手有利なし | 0.00269800 | 0.00217837 |
| プロビット生成・先手有利あり | 0.00334849 | 0.00365664 |

この3条件を等しく重み付けした平均MSEは改良版が約7.9%低い。
先手有利ありの条件では約9.2%悪化しており、すべての条件で優れるという結論ではない。
この比較はRankNetの基礎版と改良版の選択に用いたもので、従来のNeuralSkillより優れることを示していない。
