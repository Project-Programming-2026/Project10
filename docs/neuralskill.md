# NeuralSkillの実験用実装

1対1の勝敗を使い、選手ごとに実力の平均と標準偏差を推定する。
先後を使う場合は、試合前に分かる先後 `z=±1` を `conditions.csv` から読み込む。
潜在実力と真の勝率はデータ生成・評価用の別の作業先に置く。

## 勝率と更新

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
モデルを `runs/run_XXXX/neuralskill_曲線名.json` に保存する。
`project10_neuralskill predict <model.json> [--propagate|--weighted]` は評価run IDを読み、
既存の共通評価器に互換のCSVを保存する。
`--propagate` は局所伝播、`--weighted` は局所伝播と重み付けを有効にする。
後者では全試合分の `weights.csv` を `match_id,weight` 形式で用意する。
