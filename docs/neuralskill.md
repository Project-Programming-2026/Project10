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
予測と更新では、下記の解析式または適応積分から勝敗の確率と事後モーメントを求める。

### 積分の計算と精度確認

標準正規変数を `Z`、尺度化した実力差の平均を `c`、標準偏差を `d`、勝敗を `s=±1` とする。
プロビットと `b=0` のNeuralSkillで重みが1の場合は、ガウス分布の畳み込みと
[TrueSkill原論文の§3・Table 1](https://proceedings.neurips.cc/paper_files/paper/2006/file/f44ee263952e65b3610b8ba51229d1f9-Paper.pdf)の切断正規モーメントにより計算する。

```text
h = sqrt(1/a² + d²), t = s*c/h, r = d/h
P(result) = Phi(t)
E[Z | result] = s*r*v(t)
Var[Z | result] = 1 - r²*w(t)
v(t) = phi(t)/Phi(t), w(t) = v(t)*(v(t)+t)
```

負の裾では[既存TrueSkillと同じ連分数](trueskill.md#裾の数値計算)で `v` と `w` を計算し、桁落ちを避ける。
ロジスティック、`b>0` のNeuralSkill、重み付き尤度 `L^w` はGauss 7点とKronrod 15点の差で
区間を二分する適応積分を使う。[Gauss–Kronrodの説明](https://www.boost.org/doc/libs/1_88_0/libs/math/doc/html/math_toolkit/gauss_kronrod.html)にある埋め込み求積の方式であり、Boostへの依存は追加しない。
確率・1次・2次モーメントを同時に積分し、各区間の誤差推定を `1e-11*(質量+各モーメントの絶対値)` 以下にする。
初期区間を標準正規変数の1刻みで分け、曲線の中心と対数密度の尺度を求めた位置でも分割する。
対数密度から定数を引いて小確率のアンダーフローを避け、モーメントはその位置からの差で計算する。
区間外の正規分布の裾と尤度の単調性から、除外した質量・モーメントの上界を評価する。
左右それぞれの上界が質量の `5e-13` 未満になるまで範囲を広げる。
区間分割24段、範囲拡張20回、右端65536の上限内で精度を確認できなければエラーにする。
これらは数値計算上の選択であり、厳密な誤差保証ではない。

[数値テスト](../tests/trueskill_tests.cpp)は傾き `0.2,1,2,4` について、プロビットの予測を解析解と絶対誤差 `1e-12` で照合する。
各曲線の予測・更新を、標準正規変数の−32〜32を8,000分割と16,000分割した独立のSimpson積分と照合する。
許容絶対誤差は予測 `1e-10`、更新後の平均・標準偏差 `1e-9` とする。
先後、勝敗の反転、非線形係数 `0,0.5,0.95`、重み `0.25,2,4`、小確率、学習後のLog Lossも確認する。
たとえば平均差2、両者の標準偏差25/3、傾き4、先手効果なしのプロビットは約 `0.566864` となる。
積分精度の修正により、以前の予測・学習結果とは値が変わる。過去の正式な結果は上書きせず、比較時は新しいrunで再計算する。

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

### CUDA を使った学習

CUDA Toolkit を利用できる環境では、次の手順で CUDA 版をビルドする。

```sh
cmake -S . -B build/cuda -G Ninja -DCMAKE_BUILD_TYPE=Release -DPROJECT10_ENABLE_CUDA=ON
cmake --build build/cuda --target project10_neuralskill
./build/cuda/project10_neuralskill fit logistic --device auto
./build/cuda/project10_neuralskill fit neural --device cuda
```

`--side` を併用すると先手・後手を使って学習する。`--device auto` は省略できる。CUDA を有効にしたビルドでは、ロジスティック版は20,000試合以上で、対戦者を共有しない試合を平均32試合以上まとめられる場合に CUDA を試す。CUDA で学習を完了できない場合は、初期状態から CPU で学習する。`--device cpu` と `--device cuda` では実行先を明示でき、後者で CUDA が利用できない場合はエラーになる。

ロジスティック版は選手ごとの対戦順を保ち、互いに選手を共有しない試合の数値積分を倍精度で並列化する。モデルJSONの `training_backend` に `cpu` または `cuda` を記録する。プロビット版の学習と、学習済みモデルを使った予測は CPU で実行する。

RankNet は既定の `auto` で CPU を使う。`fit neural --device cuda` を指定すると、ミニバッチごとの勾配を倍精度で並列に計算し、重みの更新順を保つ。RankNet のモデルJSONにも `training_backend` を記録する。

### `project10_run` から学習と評価を行う

設定例の `configs/run_0008/config.json` を学習用と評価用にコピーし、それぞれの `run_id` を新しい値にする。学習用の能力・対戦組み合わせ・勝敗のシードは、評価用の対応するシードと異なる値にする。
例として学習用を13、評価用を14とする場合、`configs/run_0014/config.json` の最上位に
`"neuralskill_training_run": 13` を設定する。スキルマッチで比較する場合は、各runの設定で `"matchmaking": "glicko2_skill"` を指定する。

```bash
printf '13\n' | ./build/dev/project10
printf '14\n' | ./build/dev/project10_run --all-methods --ranking --jobs 3 --png
```

一括実行は NeuralSkill のプロビット・ロジスティックと RankNet を学習し、評価用runの同じ `matches.csv` を既存手法と追加3手法に渡す。追加3手法は別の履歴で事前に学習するため、評価用の履歴だけを使う手法とは学習条件が異なる。
`--comparison` では学習側にも先手・後手の条件付きrunを使い、条件割り当てのシードも評価用と異なる値にする。追加3手法は先手・後手を使って学習し、条件別の勝率を出力する。

評価用runの `neuralskill_models/` に、モデルJSONと学習用の設定・入力CSVを保存する。
予測CSVの名前は `neuralskill_probit.csv`、`neuralskill_logistic.csv`、`neuralskill_neural.csv`。
共通評価は対応する `*_mse.csv` と、`--ranking` 指定時の `*_ranking.csv` を出力する。比較グラフは `graphs/` に保存する。
`--reuse-existing` は保存済みモデルを使い、不足した予測や評価を補う。

### 入力の検証

モデルJSONと `weights.csv` は通常のファイルだけを受け付け、シンボリックリンクとディレクトリを拒否する。
JSONのルートはオブジェクトとし、入れ子を含む重複キーを拒否する。
`version` は整数の1、`training_run` は0以上かつ `int` の範囲内の整数、`uses_side` は真偽値で指定する。
ガウス分布モデルの `curve` は文字列、`slope`・`bend`・`side` は有限な数値で指定する。
RankNetの `weights` は37個の有限な数値、`uses_trueskill` は真偽値の `true` とする。
旧RankNetモデルでは `algorithm` と `curve` を省略できる。
任意項目の `training_log_loss` も有限な数値とし、真偽値や文字列から数値への変換は行わない。

`weights.csv` は共通CSV読み込み処理を使い、ロケールを固定して読み込む。
`match_id` は符号・空白・小数点のない非負整数とし、対戦履歴と順序・件数を一致させる。
`weight` は `0 < w <= 4` の有限な数値に限り、読み込み中のエラーも検出する。

### CLIテスト

`tests/neuralskill.cmake`・`tests/neuralskill_inputs.cmake`・`tests/neuralskill_ranknet.cmake` を既存の `cli_trueskill` から実行する。
プロビット・ロジスティックとRankNetの学習・モデル保存・予測を、先後の使用あり／なしの両方で確認し、予測CSVを共通MSE評価器へ渡す。
既存出力の保護、RankNetの再学習の再現性、旧RankNet・ガウス分布版NeuralSkillモデルの互換性、RankNetと局所伝播・重み付けの併用拒否も確認する。
不正なJSON型、重複キー、ファイル種別、CSVの不正な整数も拒否することを確認する。
実行例は `ctest --test-dir build/dev -R '^cli_trueskill$' --output-on-failure`。テスト用の入力と出力はビルド領域の専用作業先に保存する。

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

採用は[2026年11月25日のRankNet比較記録](https://github.com/Project-Programming-2026/Project10/tree/2b159b410dbce4ab16861ff6c722136dad97e4e7/experiments/neuralskill-ranknet-20261125)に基づく。
実験ファイルはコミット `2b159b4` の履歴から参照する。
学習runは1300・1310・1320、評価runは各学習runの次の8件である。
コード版、全シード、入力・モデル・予測・評価CSVの保存物と再生成手順は同記録を参照する。
各条件8試行の200試合時点の平均MSEは次のとおり。
基礎版は勝率と試合数だけを入力し、改良版はTrueSkillの特徴も入力する。

| 条件 | 基礎版 | 改良版 |
| --- | ---: | ---: |
| プロビット生成・先手有利なし | 0.00268553 | 0.00220765 |
| ロジスティック生成・先手有利なし | 0.00269800 | 0.00217837 |
| プロビット生成・先手有利あり | 0.00334849 | 0.00365664 |

この3条件を等しく重み付けした平均MSEは改良版が約7.9%低い。
先手有利ありの条件では約9.2%悪化しており、すべての条件で優れるという結論ではない。
この比較はRankNetの基礎版と改良版の選択に用いたもので、従来のNeuralSkillより優れることを示していない。
