# Project10 — 競技における様々な条件下での適切なレーティング

プロジェクト実験2026・第10班のリポジトリです。仮想的な対戦データを使い、レーティング手法が対戦勝率をどれだけ正確に推定できるか、対戦数とともに誤差がどう変化するかを比較します。

現在は、データ生成、Elo・Glicko・Glicko-2・TrueSkillの予測、共通MSE評価、単一runの比較グラフ生成を実装しています。`project10_run` で全工程を一括実行し、`--reuse-existing` で検証済みの既存成果物を再利用できます。追加2手法は、`--all-methods` による[6手法の一括実行](#6手法の一括実行固定参照)と、`--comparison` による[先手有利あり／なしの比較](#先手有利ありなしの比較実験)に対応しています。C++17・CMakeでビルドし、CTestで検証できます。

統合レーティングを含む固定履歴の比較は `project10_run --experiment p0` または `--experiment all` で実行できます。実験設定の作成、学習、S0・S1の比較、集計と再開の手順を記載しています。[P0・全手法の固定履歴比較](docs/full-experiment.md)

`project10_evaluate`・`project10_plot` は、[任意CSVのMSE評価・比較描画](docs/csv-comparison.md)にも対応しています。表示名・run ID・CSVパスを複数指定し、同じ手法のパラメータ違いや異なるrunの結果を比較できます。

## 目次

- [研究背景・目的](#background)
- [扱うレーティングアルゴリズム](#扱うレーティングアルゴリズム)
- [初期実験の方法（実装予定）](#experiment-plan)
- [ディレクトリ構成](#ディレクトリ構成)
- [環境構築・実行方法](#setup)
- [開発体制・進め方](#development)
- [参照資料](#参照資料)

<a id="background"></a>

## 研究背景・目的

研究テーマは、2026-09-18の会議で「競技における様々な条件下での適切なレーティング」と決まりました。競技の条件に応じて既存手法の特徴と限界を調べ、その結果から改善方法を検討します。[第2回会議](https://app.notion.com/p/3de751d0ef6d80e3be41c702bcd0bbff)

初期実験では、生成モデルで仮定した能力から対戦勝率と勝敗履歴を作り、同じ履歴を各手法に与えて比較する方針です。「仮定した能力」「生成モデル上の真の勝率」「推定レート」「予測勝率」を区別します。真の勝率とは仮想モデル内の正解値であり、現実の人間の実力を測定した値ではありません。[第7回会議](https://app.notion.com/p/3f9751d0ef6d80638dc5defdc6a09deb)

授業の目的は、チームで動くシステムを完成させ、設計・実装・検証を通して学んだことを説明することです。見た目や周辺機能よりも、比較実験の中核と評価・考察を優先します。生成したゲームの性質が評価結果に影響するため、特定のモデルでの優劣をすべての競技へ一般化しません。[チーム開発ハブ](https://app.notion.com/p/3d8751d0ef6d81c6944ad100e7eb5e69)、第6回会議の教員コメントを参照してください。

## 扱うレーティングアルゴリズム

第7回会議に記載された初期比較の対象は次の4手法です。実装した数式と定数の根拠は[参考資料](docs/references.md)に記録します。

| 手法 | 比較での位置付け | 状態 |
| --- | --- | --- |
| Elo | 既存手法の比較対象 | 実装済み |
| Glicko（初代） | Glicko-2と区別して比較 | 更新・予測CSV出力を実装 |
| Glicko-2 | Glickoと区別して比較 | 予測CSV出力・一括実行に接続（期間・評価間隔10に限定） |
| TrueSkill | 初期実験では1対1・引き分けなしに限定 | 更新・予測CSV出力を実装 |

独自の提案手法v0は、既存手法の初期比較を踏まえて検討する予定です。仕様と担当は未確定で、既存手法より優れるという結果もまだありません。多次元能力、相性、実力の時間変化、マッチング方式の比較は拡張候補です。

<a id="experiment-plan"></a>

## 初期実験の方法（一部実装済み）

以下は[第7回会議（2026-10-16）](https://app.notion.com/p/3f9751d0ef6d80638dc5defdc6a09deb)の「決定値・保留理由」欄と末尾の「決定事項」に基づきます。同じページには会議前の未決定表記や説明用サンプルも残っているため、細部が曖昧なものは後述の確認事項として扱います。

| 項目 | 議事録上の初期条件 |
| --- | --- |
| 対戦形式 | 1対1、引き分けなし、実験中の能力は固定 |
| 能力 | 1次元、標準正規分布から生成 |
| 試合ごとの変動 | 全員共通のパフォーマンス標準偏差 `σ_g = 1` |
| 勝率生成 | 共通の変動幅を持つ1次元プロビットモデル |
| 人数 | 1,000人。動作確認は少人数で行う |
| 対戦数 | 1人当たり200試合 |
| 対戦相手 | ランダムに選択し、全手法へ同じ対戦履歴を渡す。具体的な組み方は要確認 |
| 評価間隔 | 各人10試合ごとに集計 |
| 主指標 | 生成モデルの勝率と予測勝率の平均二乗誤差（MSE）、試合数に対する誤差の推移 |
| 乱数の管理 | 能力、対戦組み合わせ、勝敗生成を分けて管理。シード値と試行数は未確定 |

勝率生成式は次のとおりです。`θ_i` はプレイヤー `i` の仮定した能力、`Φ` は標準正規分布の累積分布関数です。`σ_g` は試合ごとの変動であり、各レーティング手法が持つ推定の不確実性とは別です。

$$
p_{ij}=\Phi\left(\frac{\theta_i-\theta_j}{\sqrt{2}\sigma_g}\right)
$$

処理は次の順序です。`project10_run` で同じ生成データを使い、4手法について手順1〜5を接続できます。

1. 仮想プレイヤーと正解の勝率を生成し、共通の対戦履歴を作る。
2. 各手法にプレイヤーIDと観測済みの対戦履歴を渡す。潜在能力と正解の勝率は渡さない。
3. 各手法が共通の評価時点・プレイヤーペアに対する予測勝率を個別のCSVへ出力する。
4. 共通の評価処理で、各手法の予測と正解の勝率を照合してMSEを計算する。
5. 手法ごとのMSEをCSVへ出力し、対戦数に対する誤差の推移をグラフにする。

評価対象のペア集合を `S` とすると、MSEは `Σ(予測勝率 − 正解勝率)² / |S|` です。議事録の形式例では自己対戦を除き `i < j` のペアを扱います。1,000人では499,500組です。レートそのものの尺度や、集団のレート分布が正規分布に近いかだけで手法の優劣を判定しません。

### チームで最終確認すること

- **対戦数と対戦順**：各人200試合・全100,000試合を揃えるため、下記のシャッフルによるラウンド方式を実装しました。議事録の「ランダムに選択」を具体化する実装案であり、短い最終期間の扱いとともにチームの最終確認が必要です。
- **更新期間**：決定表には「毎試合（Glicko以外）／10試合1期間（Glicko）」、設定例の説明には「Glicko・Glicko-2は各人10試合の期間」とあり、Glicko-2の扱いに曖昧さがあります。期間の意味と更新順を統合前に確認します。評価間隔と更新間隔は区別します。
- **再現条件**：能力・対戦組み合わせ・勝敗はそれぞれ独立した `std::mt19937_64` を使用します。潜在能力は `std::normal_distribution<double>`、ペア分けは `std::shuffle()`、勝敗は `std::bernoulli_distribution` で生成します。正式なシード値、複数試行の本数、各手法の初期値・パラメータ・予測式は別途確定します。議事録のシード・予測値・MSEの例は実験結果として使いません。
- **入出力契約**：現在の設定と実装済みCSVは後述の仕様を使用します。未実装のCSV・更新期間等は議事録を確認してから追加します。1試行につき1つの設定を用意する運用を維持します。
- **追加評価**：実行時間・メモリ測定は副次的な評価候補です。IS計算サーバーの利用条件やCPU固定は未確認です。

## ディレクトリ構成

現在の構成です。`build/` と `runs/` はローカルの生成物で、Git管理対象から除外します。

```text
.
├── .github/
│   └── PULL_REQUEST_TEMPLATE.md    PR本文のテンプレート
├── configs/
│   └── run_0000/config.json        1試行分の設定例
├── docs/
│   ├── plotting.md               描画方式の比較・依存・検証記録
│   ├── references.md             実装の参考資料と採用範囲
│   └── samples/
│       └── run_0000-provenance.md 共有サンプルの来歴と再現確認
├── samples/
│   ├── README.md                  共通データの利用範囲と共有方法
│   ├── run_0000/                  従来のID・潜在能力・設定・ハッシュ
│   └── run_0001/                  共通のID・対戦履歴・設定・ハッシュ・来歴
├── include/project10/
│   ├── ratings/trueskill.hpp      TrueSkillの状態・更新・予測API
│   ├── io/
│   │   ├── process.hpp            シェルを使わない外部プログラム起動
│   │   ├── config.hpp             設定読み込みの公開ヘッダー
│   │   ├── csv.hpp                CSV入出力の公開ヘッダー
│   │   └── run_lock.hpp           生成・評価で共用するrunの排他処理
│   ├── evaluation/
│   │   ├── mse.hpp                MSE評価の型と公開インターフェース
│   │   ├── reuse.hpp              検証済み成果物の再利用計画
│   │   └── run.hpp                保存済みrunの評価サービス
│   │   ├── plot.hpp               単一runのMSE描画インターフェース
│   │   └── mse.hpp                MSE評価の型と公開インターフェース
│   └── simulation/
│       ├── run.hpp                1試行の生成・保存サービス
│       ├── players.hpp            プレイヤーID生成の公開ヘッダー
│       ├── latent_parameters.hpp  潜在能力生成の公開ヘッダー
│       ├── probit.hpp             真の勝率計算の公開ヘッダー
│       └── matches.hpp            対戦履歴生成とMatch型の公開ヘッダー
├── src/
│   ├── run_main.cpp               4手法の一括実行・既存成果物の再利用
│   ├── predict_main.cpp           Elo/Glicko-2の既存関数への入口
│   ├── trueskill_main.cpp         1試行のTrueSkill予測の入口
│   ├── ratings/trueskill.cpp      TrueSkillの更新・予測
│   ├── main.cpp                   生成CLIの対話・結果表示・終了コード
│   ├── evaluate_main.cpp          評価CLIの対話・結果表示・終了コード
│   ├── evaluation/
│   │   ├── MSE.cpp                予測の検証と評価時点ごとのMSE計算
│   │   ├── reuse.cpp              既存runの設定・共通入力・予測・MSEの再利用検査
│   │   └── run.cpp                入力検証・ロック・MSEの保存
│   ├── main.cpp                   標準入力・生成・出力処理の統括
│   ├── evaluate_main.cpp          1試行・1手法の評価処理の統括
│   ├── plot_main.cpp              1試行のMSE比較グラフ生成の入口
│   ├── evaluation/
│   │   ├── plot.cpp               検証済みMSEの描画・gnuplot起動
│   │   └── MSE.cpp                予測の検証と評価時点ごとのMSE計算
│   ├── io/
│   │   ├── process.cpp            Linux・Windowsのプロセス起動・待機
│   │   ├── config.cpp             JSON読み込み・検証・設定の保存
│   │   └── csv.cpp                生成CSVの出力・評価CSVの入出力
│   └── simulation/
│       ├── run.cpp                設定読み込み・生成・出力検証・保存
│       ├── players.cpp            プレイヤーIDの生成
│       ├── latent_parameters.cpp  潜在能力の生成
│       ├── probit.cpp             プロビットモデルによる真の勝率計算
│       ├── win_probability.cpp    モデル切替・条件付き勝率・ロジスティック計算
│       └── matches.cpp            ラウンドごとのペア分け・勝敗生成
├── tests/
│   ├── reuse.cmake               再利用・途中工程からの実行・不正入力・gnuplotでの描画
│   ├── batch.cmake               一括実行と個別実行の結果照合・出力保護・異常時の処理・gnuplotでの描画
│   ├── batch_probe.cpp           推定入力分離・全工程のロック保持の観測
│   ├── trueskill_tests.cpp        数値積分・CSV・評価時点の検証
│   ├── trueskill.cmake            生成→TrueSkill→MSEの結合確認
│   ├── run_services_tests.cpp     非対話呼び出し・上書き保護・ロックの確認
│   ├── plot_tests.cpp             MSE描画入力の正常系・異常系
│   ├── plot.cmake                 描画CLIとSVG・PNGの結合確認
│   ├── plot_renderer_stub.cpp     描画失敗処理の検証用代替プログラム
│   ├── simulation_tests.cpp       生成器・勝率計算の単体確認
│   ├── evaluation_tests.cpp       MSEの手計算照合・CSV検証・初期規模確認
│   ├── evaluation.cmake           評価CLIの入出力・上書き拒否・排他確認
│   └── generation.cmake           設定・CSV・再現性・上書き確認の結合確認
├── third_party/
│   ├── README.md                  依存の版・出典・更新方針
│   └── nlohmann/                  json.hppとLICENSE.MIT（JSONライブラリ）
├── CMakeLists.txt                 実行ファイル・共通ライブラリ・CTest
├── .editorconfig                  UTF-8・LF・C++の2スペースインデント
├── .gitattributes                 共有データの改行変換を抑止
├── .gitignore                     実験結果・ビルド生成物等の除外
├── README.md    研究の概要、計画、実装状況、参加方法
└── AGENTS.md    開発規約、テスト、再現性、公平な比較の制約
```

設定・コード・結果はそれぞれ `configs/`・`src/` と `include/`・`runs/` に分けます。チームで共有する固定データは `samples/` に置きます。未実装機能のディレクトリやファイルは、実装時に作成します。

<a id="setup"></a>

## 環境構築・実行方法

議事録末尾の決定事項では、**実装言語はC++に統一し、グラフ生成のみPythonを認める**方針です。開発基盤はC++17・CMakeを使用します。C++17の `std::filesystem` が利用できるコンパイラと標準ライブラリ、CMake 3.20以上、ビルドツールが必要です。Ninjaを使う場合はNinjaを、Visual Studioを使う場合はC++ビルドツールを用意してください。現在のビルドとテストにPythonは不要です。

JSONは同梱のnlohmann/json 3.12.0のみを使用します。CMake構成時のネットワーク取得は行いません。依存の管理方針は[third_party/README.md](third_party/README.md)を参照してください。

リポジトリの取得にはGitとGitHub上のアクセス権が必要です。新しく取得する場合は、配置したい親ディレクトリで次を実行します。

```sh
git clone https://github.com/Project-Programming-2026/Project10.git
cd Project10
```

すでに取得済みの場合は、そのリポジトリのルートで作業してください。

### ビルド

NinjaとC++17コンパイラがPATHにある環境では、Windows・Linuxとも次の手順でビルドします。

```sh
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/dev
ctest --test-dir build/dev --output-on-failure
```

WindowsでVisual Studioのジェネレーターを使う場合は、別のビルドディレクトリを指定します。

```sh
cmake -S . -B build/vs
cmake --build build/vs --config Debug
ctest --test-dir build/vs -C Debug --output-on-failure
```

WindowsではGCC 16.2.0（MSYS2 UCRT64）・CMake 4.4.4・Ninja 1.13.2でビルドとCTestを確認しています。Linuxでは2026-10-19にWSL2 Ubuntu 24.04.5 LTS・GCC 13.3.0・CMake 3.28.3・Ninja 1.11.1で、DebugビルドとCTest全14件の成功を確認しました。Linuxのリンク保護テストもスキップせず成功しています。Visual Studio手順は未検証です。

`project10_core` に設定・生成・評価処理、`project10` に生成の入口、`project10_evaluate` に評価の入口、`project10_plotting`・`project10_plot` に描画処理と入口をまとめ、全 `.cpp` を明示的に登録しています。テスト不要の構成は `-DBUILD_TESTING=OFF` で作成できます。Ninjaがない環境では別領域で `cmake -S . -B build/make -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Debug` と構成し、以降のビルド・CTestにも `build/make` を指定できます。

### Windowsでバッチから実行

リポジトリ直下の [generate_ground_truth.bat](generate_ground_truth.bat) をダブルクリックすると、リポジトリのルートを作業ディレクトリとして、前述のNinja手順でビルドした `build/dev/project10.exe` を起動します。`Enter run ID:` と表示されたら、用意した設定のrun IDを入力します。設定の準備方法は次節を参照してください。設定やrun IDの自動作成は行いません。

PowerShellからも起動できます。

```powershell
.\generate_ground_truth.bat
```

バッチは実行のみを行います。コードを変更した場合は、起動前に `cmake --build build/dev` で再ビルドしてください。実行ファイルがなければエラーで停止します。プログラム終了後は結果を確認できるように画面を保持します。

### 設定と1試行の手動実行

#### PowerShell

実行時の作業ディレクトリはリポジトリのルートです。以下はPowerShellでrun ID `1` の設定を準備して実行する例です。すでに同じIDの設定や結果がある場合は、別の未使用IDを選んでください。

1. リポジトリへ移動し、新しい設定ディレクトリを作って既存の設定をコピーします。`New-Item` は同名ディレクトリがあればエラーで停止します。その場合は既存設定を確認し、上書きせず別のIDを使ってください。

   ```powershell
   Set-Location C:\Code\Project10
   New-Item -ItemType Directory -Path .\configs\run_0001 -ErrorAction Stop
   Copy-Item -LiteralPath .\configs\run_0000\config.json -Destination .\configs\run_0001\config.json
   ```

2. `configs/run_0001/config.json` をエディターで開き、`run_id` を `1`、小規模な確認用の `num_players` を `8` に変更して保存します。その他の項目は維持します。

3. Ninjaでビルドした実行ファイルを起動します。

   ```powershell
   .\build\dev\project10.exe
   ```

4. `Enter run ID:` と表示されたら `1` を入力してEnterを押します。成功すると、`runs/run_0001/` に設定と4つのCSVが保存されます。

既存のrun ID `0` を使う場合は `configs/run_0000/config.json` が読み込まれます。`runs/run_0000/` がすでに存在すると上書き確認が表示されます。開発用データを再生成するときだけ `y` または `Y` を入力してください。正式な比較実験の結果を残す場合は、新しいrun IDと設定を用意します。

#### bash（Linux）

リポジトリのルートで次を実行します。新規ディレクトリの作成に成功した場合だけ設定をコピーします。既存の同名ディレクトリがある場合は、別のrun IDを選んでください。

```bash
mkdir configs/run_0001 && cp configs/run_0000/config.json configs/run_0001/config.json
```

`configs/run_0001/config.json` をエディターで開き、`run_id` を `1`、`num_players` を `8` に変更します。前述のNinja手順でビルド後、次を実行し、`Enter run ID:` に `1` を入力します。

```bash
./build/dev/project10
```

出力先と上書き確認はPowerShellの場合と同じです。サンプルのbash向けチェックサム照合は[共有データの説明](samples/README.md)を参照してください。

Visual StudioのDebugビルドでは `.\build\vs\Debug\project10.exe` を実行します。入力は0以上の `int` の範囲の整数で、`0.5` や `0 abc` は拒否します。IDは最低4桁にゼロ埋めされ、`0` は `configs/run_0000/config.json`、`12345` は `configs/run_12345/config.json` に対応します。コマンドライン引数による設定指定や複数試行の一括実行はありません。

[configs/run_0000/config.json](configs/run_0000/config.json)は既存の設定例です。掲載されている3種類のシードは議事録由来の説明用の値であり、正式な実験シードとして確定したことを意味しません。小規模な確認には、この設定を新しい `configs/run_XXXX/config.json` へコピーして、`run_id` と `num_players`（例：8人）を変更します。さらに短い確認には `matches_per_player` を5、`rating_period_matches_per_player` を2にできます。TrueSkill・MSEまで実行する場合は `evaluation_interval_matches_per_player` も2など総対戦数以下へ変更します。他の条件とCSV名は維持してください。

| 設定 | 現在の扱い |
| --- | --- |
| `run_id` | 標準入力のIDと一致する非負の整数 |
| `num_players` | 2以上の偶数。IDは0から人数−1まで。奇数人数は拒否 |
| `matches_per_player` | 正のint範囲の整数。1人当たりの試合数＝ラウンド数 |
| `rating_period_matches_per_player` | 正のint範囲の整数。1期間のラウンド数。最終期間の端数は許可 |
| `matchmaking` | `uniform_random`（ラウンドごとのシャッフル）または `glicko2_skill`（Glicko-2の推定レートによる対戦） |
| `ability_distribution` | `type` は `normal`、有限な `mean` と正の有限な `std` |
| `seeds` | 非負の64ビット整数。`ability` は潜在能力、`matching` はペア分け、`result` は勝敗に使用 |
| `performance_std` | `probit_1d`で必須の正の有限値。各人のパフォーマンス標準偏差 |
| `logistic_scale` | `logistic_1d`で必須の正の有限値。誤差差分の尺度。`performance_std`との併記は拒否 |
| `model` | `probit_1d`または`logistic_1d`。モデル名の省略・未知名は拒否 |
| `files` | 出力名は `players.csv`・`latent_parameters.csv`・`ground_truth.csv`・`matches.csv` に限定 |
| その他の実験条件 | スナップショットへ保持。生成時は評価を実行せず、評価用プログラムが保存済みの評価間隔と手法別ファイル名を使用する |

設定の欠落・不正JSON・同じオブジェクト内の重複キー・型や範囲の誤りは、エラーを表示して終了コード1で終了します。モデルに対応しない尺度の指定と未知のマッチング方式も拒否します。将来の全入出力を検証するJSON Schemaは未整備です。

ロジスティックモデルの小規模な設定例は[configs/run_0010/config.json](configs/run_0010/config.json)です。`project10_run`でrun ID `10`を指定し、6手法なら`--all-methods`も付けます。既存runがある場合は未使用IDへ設定をコピーし、`run_id`も変更してください。既存プロビット設定の変更は不要です。[数式・尺度変換・S0/S1・処理フロー・独立検証](docs/win-models.md)に採用した実装判断を記載しています。

### 対戦生成方式（実装案）

`uniform_random` は、全プレイヤーIDを各ラウンドで `std::shuffle()` し、隣接する2人を順に対戦させる方式として実装しました。各人は1ラウンドに必ず1試合を行い、全 `matches_per_player` ラウンドを実行します。自己対戦はなく、別ラウンドでの同一ペアの再戦は許可します。人数は2以上の偶数に限定し、奇数人数の休み番は実装していません。

これは第7回会議の「ランダムに選択」を、各人の対戦数が揃う形へ具体化した実装案です。無制約に毎試合2人を独立抽選する方式とは対戦履歴の分布が異なるため、正式な比較への採用はチームで最終確認してください。

ペア分け用の `std::mt19937_64` は `seeds.matching`、勝敗用は `seeds.result` で実行開始時に一度だけ初期化します。各対戦のA側の真の勝率を共通APIの `winProbability()` で計算し、`std::bernoulli_distribution` から勝敗を生成します。プロビットでは従来の計算関数を呼びます。`ground_truth.csv` の再読み込みは行いません。能力は `seeds.ability` で別に生成し、勝敗や能力の乱数消費がペア分けを変えないようにします。

`glicko2_skill` では、期間終了時の Glicko-2 の推定レートを使って、次の期間にレートの近い相手を選びます。同じ期間内にまだ対戦していない相手を優先します。総対戦数は更新期間の倍数にしてください。この設定で生成した `matches.csv` を、一括実行で全手法に渡します。スキルマッチには新しい run ID を使います。

保存済みの履歴の連結成分数・再戦率・先後の回数差などは、[マッチングの診断指標](docs/matching-diagnostics.md)で評価間隔ごとに集計できます。

### 出力と上書き確認

成功時は次の5ファイル（設定と4つのCSV）を出力します。プロビットの開発用runでは、既存の `runs/run_XXXX/` がある場合は空でも `Overwrite config.json and the 4 generated CSV files? [y/N]:` と確認します。`y` または `Y` を入力した場合だけ、この5ファイルを現在の設定で上書きします。ロジスティックを含む既存runの再生成・モデル切替と比較用runの上書きは、確認に同意しても拒否します。空欄・`n`・その他の入力・入力終了では、既存ファイルを変更せず終了コード1で中止します。フォルダー全体や無関係なファイルは削除しません。

上書きは開発中の動作確認用です。正式な比較実験の結果は、新しいrun IDで保存してください。同じシードでも人数・分布・`performance_std`・コード・実行環境が変われば結果が変わる可能性があります。

書き込み前に5つの出力先をすべて検査し、シンボリックリンク（リンク先が存在しない場合を含む）、複数のハードリンクを持つファイル、通常ファイル以外の既存エントリがあれば、どの出力ファイルも更新せずに停止します。

同じrunへの同時書き込みは `runs/.run_XXXX.lock/` の排他的作成で防ぎます。新規生成・上書きのどちらも、確認から設定保存までロックを保持し、使用中のrunは拒否します。正常終了・中止・例外時には解除しますが、強制終了などでロックが残ることがあります。その場合は同じrunを使用するプロセスがないことを確認し、残存結果を確認・保管してから、その空のロックディレクトリだけを手動で取り除いてください。

```text
runs/run_XXXX/
├── config.json             読み込んだ設定のスナップショット
├── players.csv             列：player_id
├── latent_parameters.csv   列：player_id,theta_0
├── ground_truth.csv        列：player_a,player_b,p_a_wins
└── matches.csv             列：match_id,period_id,player_a,player_b,result_a
```

`ground_truth.csv` は自己対戦を除く `i < j` の各ペアについて、`player_a` が勝つ確率を保存します。逆方向は `1 - p_a_wins` で復元できます。人数を `N` とするとデータ行数は `N(N-1)/2` で、8人では28行、1,000人では499,500行（いずれもヘッダーを除く）です。浮動小数点数は `max_digits10` の精度で出力します。プロビットは `std::erfc()`、ロジスティックはオーバーフローを避ける形の指数計算を使います。能力は有限値、選択したモデルの尺度は正の有限値に限定します。勝率の計算に追加の乱数は使いません。

JSONの未使用項目もスナップショットに残します。潜在能力と真の勝率は生成・評価・検証専用であり、将来のレーティング手法へ渡しません。書き込み失敗時には一部のファイルだけが作成・更新される場合があります。同じrun IDで再実行すると再び上書きを確認します。失敗した試行の結果も担当者が確認・保管し、正式な比較実験は別のrun IDで記録してください。

同じシード・設定・実行環境では生成結果を再現します。標準ライブラリが異なると正規分布の乱数列は一致するとは限らないため、比較する手法には生成済みの共通データを渡し、コンパイラ・標準ライブラリ・設定・入力のハッシュを記録します。

`matches.csv` の仕様は次のとおりです。

| 列 | 意味 |
| --- | --- |
| `match_id` | 0始まりの連番。CSVの行順が試合順 |
| `period_id` | 0始まり。`ラウンド番号 / rating_period_matches_per_player` の整数除算 |
| `player_a`・`player_b` | シャッフル後の隣接するプレイヤーID。A・Bの並びを保持 |
| `result_a` | Aが勝てば1、負ければ0。引き分けなし |

試合総数は `num_players * matches_per_player / 2` です。初期条件では1,000人・200ラウンドで100,000試合、10ラウンド1期間で `period_id` は0〜19です。末尾の端数ラウンドは切り捨てず短い最終期間へ含めます。例えば5ラウンド・2ラウンド1期間なら2＋2＋1ラウンドの3期間、期間ラウンド数が総ラウンド数より大きければ全体で1つの短い期間です。この端数の扱いも実装案としてチームで確認してください。Glicko・Glicko-2の更新処理を決定・実装したことは意味しません。

### TrueSkillの更新・予測

生成済みrunに対して次を実行し、run IDを入力します。Windowsでは `.\build\dev\project10_trueskill.exe` を使います。

```sh
./build/dev/project10_trueskill
```

`runs/run_XXXX/config.json`、`players.csv`、`matches.csv` を読み、同じrunへ `trueskill.csv` を出力します。保存済み設定を使うため、現在の `configs/`、潜在能力、正解勝率は読みません。既存予測は上書きせず、入力検証と一時保存を終えてから公開します。

試合を行順に毎試合更新し、設定の `evaluation_interval_matches_per_player` ごとに全 `player_a < player_b` の予測を保存します。評価時点で各人の対戦数が揃わない履歴は拒否します。評価間隔と `rating_period_matches_per_player` は独立です。例えば各人5試合・評価間隔2・期間幅3なら2・4試合時点を出力し、最後の1試合も検証・更新します。初期時点と端数時点は共通評価に合わせて出力しません。

原版TrueSkillを1対1・引き分けなしに限定し、`mu0=25, sigma0=25/3, beta=25/6, tau=25/300` を採用しています。[原典・更新式・定数・裾の近似と独立検証](docs/trueskill.md)を参照してください。正式比較のパラメータはチームで確認します。

生成からグラフまでは `project10` → `project10_trueskill` → `project10_evaluate` → `project10_plot` の順に、各CLIへ同じrun IDを入力します。評価CLIでは続けて手法名 `TrueSkill` を入力します。

### 予測CLIの任意ファイル入出力

全6手法を扱う予測CLI（`project10_predict`・`project10_glicko`・`project10_trueskill`）では、既定の `matches.csv` や規定の出力ファイル名に加えて、コマンドラインオプションで入出力ファイルを任意に指定できます。既存の引数なし呼び出しと一括実行 `project10_run` の動作は変わりません。

- `--matches <path>`: 対戦履歴CSVの入力パスを指定します（既定は `matches.csv`）。
- `--output <path>`: 予測CSVの出力パスを指定します（既定は設定ファイルに記載された手法別の出力ファイル名）。
- `--rating-output <path>`: `project10_predict` の `Glicko2` 実行時に最終レートCSVの出力先を指定します。`--output` だけを指定し `--rating-output` を省略した場合、既定の `glicko2_rating.csv` は作成しません。
- `--conditions <path>`・`--online-output <path>`: `project10_predict` の比較用 `AdvantageElo` 実行時に、条件CSVの入力先と試合前予測ログの出力先を指定します。`--output` だけを指定し `--online-output` を省略した場合、既定の `online_predictions.csv` は作成しません。
- パス解決と保護: ディレクトリ区切りを含まないファイル名だけを指定すると `runs/run_XXXX/` 配下に、ディレクトリ区切りを含む相対パスまたは絶対パスを指定するとその場所に解決します。既存の出力先やシンボリックリンクへの上書きは拒否し、対象runと出力先のロックを保持した状態で書き込みます。

`project10_glicko` と `project10_trueskill` は位置引数で `runID` を渡すことも、省略して標準入力から渡すこともできます。各CLIの詳細は `--help` で表示できます。

```sh
./build/dev/project10_predict 0 Elo --matches alt_matches.csv --output elo_alt.csv
./build/dev/project10_glicko 0 --matches alt_matches.csv --output glicko_alt.csv
./build/dev/project10_trueskill 0 --matches alt_matches.csv --output trueskill_alt.csv
```

任意の出力CSVは、[任意CSVのMSE評価・比較描画](docs/csv-comparison.md)の手順に従って `project10_evaluate --input` で評価できます。

### 予測CSVのMSE評価

生成済みの `runs/run_XXXX/` に、保存済みの `config.json`、`players.csv`、`ground_truth.csv` と、評価する1手法の予測CSVを用意します。`configs/` の現在の設定は読みません。TrueSkillの予測CSVは前節のCLIで生成できます。

Ninjaでビルドした場合、リポジトリ直下で次を実行します。Windowsでは `.\build\dev\project10_evaluate.exe` を使用します。

```sh
./build/dev/project10_evaluate
```

run ID、続いて `Elo`・`Glicko`・`Glicko2`・`TrueSkill`・`AdvantageElo`・`rankedGlicko2` のいずれかを入力します。1回で1試行・1手法を処理し、他の手法の予測CSVは不要です。設定の `files.predictions` と `files.mse` には既定の手法別ファイル名を指定します（例：`elo.csv` → `elo_mse.csv`）。追加2手法の比較上の制約は後述の6手法モードを参照してください。

| ファイル | ヘッダー |
| --- | --- |
| 各手法の予測CSV | `run_id,matches_per_player,player_a,player_b,predicted_p_a_wins` |
| 手法別MSE CSV | `run_id,matches_per_player,mse` |

予測確率は `player_a` が勝つ確率です。各評価時点に全 `player_a < player_b` のペアを1行ずつ含めます。行順は問いません。評価時点は `evaluation_interval_matches_per_player` の正の倍数で、総対戦数以下に限ります。例えば25試合・間隔10では10・20だけを評価し、0・25は含めません。評価時点がない設定は拒否します。この端数の扱いは今回の実装方針であり、Glicko系の更新期間を決定するものではありません。

計算は各時点の全ペアの二乗誤差を `N(N-1)/2` で割ります。正解勝率を二次元配列に保持し、予測は1行ずつ検証・集計します。自己対戦や逆順ペアは受け付けません。欠落・重複・未知のID・run IDや評価時点の不一致・不正な数値をエラーにします。入力は数値だけのCSVとし、LF・CRLFに対応します。引用符付きのセルは対象外です。

生成と共通のrunロックを保持し、全入力の検証と一時ファイルの保存を終えてから、ハードリンク作成でMSE CSVを公開します。この操作は出力先が存在すれば失敗するため、ロックを使わない別処理が直前に保存したファイルも置き換えません。公開後に一時ファイルを削除します。ロック領域と出力先は同一ファイルシステムに置き、ハードリンク非対応などで作成できない場合はエラーで停止します。既存のMSE出力はリンクも含めて拒否し、上書き確認は行いません。`samples/` には正解勝率が含まれないため、評価には来歴に沿って再生成し、ハッシュを照合した正解情報が別途必要です。

### 予測勝率に基づく順位距離の評価

[第13回会議（2026-11-13）](https://app.notion.com/p/416751d0ef6d809181a2f75fca13dbcc)で提案された順位評価について、既存6手法の予測CSVを共通の評価手順で扱うため、期待勝利数スコアの順位に基づく3指標（定義ID `expected_wins_borda_half_tie_v2`）を実装しています。各手法の内部推定ロジックとCSV形式を変えずに比較できる一方、Glicko・Glicko-2・TrueSkillのように予測勝率が不確実性（`RD` や `σ`）にも依存する手法では、この順位が内部レート（`r`・`μ`）の順序と一致しない場合があります。例えば4人Glickoで $(r,\mathrm{RD})$ が $A=(1600,100), B=(1599,50), C=(1000,50), D=(900,50)$ のとき、レート順は $A>B>C>D$ ですが、期待勝利数は $S_A=2.442276 < S_B=2.445880$（$S_C=0.707412, S_D=0.404432$）となり、BがAを上回ります。したがって本指標は「内部レート順位の精度」ではなく「予測勝率行列が誘導する総合序列の精度」を測る定義であり、正式採用と同順位・正規化不能条件の扱いはチームで合意を記録する必要があります。

各評価時点・プレイヤー $i$ のスコアは $S_i=\sum_{j\neq i} p_{ij}$（$p_{ji}=1-p_{ij}$、条件付き6列CSVは $z=\pm 1$ の等重み平均 $0.5(p_{ij}(+1)+p_{ij}(-1))$）です。真の潜在能力差 $\Delta\theta_{ij}=\theta_i-\theta_j$ とスコア差 $\Delta S_{ij}=S_i-S_j$ から逆転指標 $I_{ij}$（逆転は `1`、同方向または両方同値は `0`、片側のみ同値は `0.5`）を定め、Kendall距離 $D_{\mathrm{K}}=\sum_{i<j} I_{ij}$（範囲 $[0, N(N-1)/2]$）、重み付きKendall距離 $D_{\mathrm{WK}}=\sum_{i<j}|\theta_i-\theta_j|\,I_{ij}$（範囲 $[0, W]$、$W=\sum_{i<j}|\theta_i-\theta_j|$）、正規化重み付きKendall距離 $D_{\mathrm{NWK}}=D_{\mathrm{WK}}/W$（範囲 $[0, 1]$）を計算します。片側同値の罰則 `0.5` は実装上の仮仕様であり、全員同一能力（$W=0$）や非有限値は例外で停止します（時間・空間計算量は $O(TN^2)$、$N=1{,}000, T=20$ で勝率配列約80 MB）。 期待勝利数の差が $4(N-1)\varepsilon$ 以下のペアは同順位として扱います。$\varepsilon$ は `double` の機械イプシロンで、許容差は勝率の反転・条件平均・加算で生じる丸めを見込んだ値です。潜在能力の同値判定は厳密比較です。

`project10_evaluate --ranking`、`project10_plot --ranking`、`project10_run --ranking` で利用でき、`<手法>_ranking.csv`（列 `run_id,matches_per_player,kendall_distance,weighted_kendall_distance,normalized_weighted_kendall_distance`）と3種類の順位グラフ（`ranking_kendall`・`ranking_weighted_kendall`・`ranking_normalized_weighted_kendall`）を出力します。単一runの `plot.gp` には `# ranking_definition: expected_wins_borda_half_tie_v2`、ファイル指定モードの `manifest.json` には `ranking_definition` を記録します。

### 共通サービス（開発者向け）

任意の複数CSVを扱う場合は、[ファイル指定モード](docs/csv-comparison.md)を使用します。`evaluateFiles`・`plotFiles` は `CsvSeriesInput { label, runID, path }` の一覧と出力名を受け取り、出力ディレクトリを返します。

`project10_core` に次の共通関数を公開しています。実行時のカレントディレクトリを基準に従来の設定・出力先を使い、既存CLIと同じ検証・保存処理を通します。

- `project10::simulation::generateRun(runID, confirm)`：設定を読み込み、1試行を生成・保存します。成功時は人数と出力先、上書き拒否時は `std::nullopt` を返します。`confirm` は既存ディレクトリ（空でも対象）の場合だけ呼ばれ、未指定・`false` は拒否です。
- `project10::evaluation::evaluateRun(runID, algorithm)`：保存済み設定と1手法の予測を検証し、MSEを保存します。出力先と、公開成功後の一時ファイル削除に失敗した場合の警告用パスを返します。既存MSEは上書きしません。
- `project10::evaluation::calculateRunMse(runID, algorithm)`：評価と同じCSV検証・計算を行い、保存せず結果を返します。既存MSEの照合にもこの関数を使います。
- `project10::evaluation::inspectReusableRun(runID, lock)`：呼び出し元のrunロックを要求し、設定・生成データ・既存予測・MSEを読み取りだけで検証します。再利用できる手法を返し、工程の実行・表示は統括CLIが担当します。

入力・確認文の表示・`y`／`Y` の解釈・成功や例外の表示・終了コードはCLIの責務です。サービスは標準入力を読まず、失敗を例外で通知します。生成の確認コールバックは可否の取得だけを行い、runのファイル操作を行わないでください。

既定では各サービスが共通の `runs/.run_XXXX.lock/` を取得・解放します。統括側がロックを保持する場合は、生成・評価・描画の末尾の `borrowedLock` 引数へ渡します。対象runとの一致を検査し、サービス側では解放しません。指定なしで同じロックを二重取得すると拒否します。生成は計算完了後、上書き確認・全出力先の事前検査から設定保存まで、評価は入力検証からMSE公開・一時ファイル削除まで保持します。中止・例外でもRAIIで解放し、取得できなかった他者のロックは削除しません。

### 1 run・4手法の一括実行

必要な依存・ビルド方法は前述と同じです。描画時はgnuplotが必要です。`project10_run`、`project10_predict`、`project10_glicko`、`project10_trueskill` を同じビルドディレクトリへ生成します。実行ファイルを移動する場合も、この4つを同じ場所に置いてください。

未使用run IDの設定を `configs/run_XXXX/config.json` に準備し、リポジトリ直下で実行します。Windowsは `.\build\dev\project10_run.exe --png` です。

```sh
./build/dev/project10_run --png
```

run IDを入力すると、生成1回 → Elo・Glicko・Glicko-2・TrueSkillの予測と各MSE → 比較グラフを順に実行します。`--png` を省略するとSVGのみです。gnuplotがPATHにない場合は `--gnuplot /path/to/gnuplot` で指定します。生成・各予測・MSE・`graphs/mse.svg`（必要なら `mse.png`）は同じ `runs/run_XXXX/` に保存します。既存CLIの個別実行も引き続き利用できます。

`--jobs 2` を付けると、同じrunで最大2手法の予測CSVを並列に生成します。既定は `--jobs 1` です。`--all-methods` や `--reuse-existing` と併用でき、再利用時は予測CSVが未生成の手法だけを起動します。各手法は専用の一時領域で動き、親プロセスが順に成果物を保存・評価します。

評価用の設定に `neuralskill_training_run` を指定すると、別のrunの履歴で学習した NeuralSkill（プロビット・ロジスティック）と RankNet も評価します。`--all-methods` と併用すると9手法になります。学習用runの準備と実行方法は [NeuralSkill の一括実行](docs/neuralskill.md#project10_run-から学習と評価を行う) を参照してください。

4手法の `files.predictions`・`files.mse` には設定例と同じ規定名が必要です。現Glicko-2実装に合わせ、一括実行は `rating_period_matches_per_player=10`、`evaluation_interval_matches_per_player=10`、`matches_per_player` は10の倍数に限定します。条件が合わない場合は生成前に停止し、黙って補正しません。手法固有の数式・定数・更新順は変更していません。

Glickoの初期レート・RD・`rd_growth` も明示指定が必要です。設定例にはこの項目がないため、利用者が条件を決めて追加してください。以下は静的能力での動作確認用の指定例で、正式比較の採用値を決めるものではありません。

```json
"glicko": {"initial_rating": 1500, "initial_rd": 350, "rd_growth": 0}
```

既定では新しいrunを作成します。保存先がすでに存在する場合は、空のディレクトリでもエラーになります。上書き確認や自動削除は行いません。実行中は共通のrunロックを保持します。各推定器は別プロセスで動作し、一時領域に複製した同一の設定・ID・対戦履歴を使います。正解情報は渡しません。既存ファイルを上書きせずに予測を保存した後、元のrunの正解情報を共通MSE評価へ渡します。Glicko-2のプロセス内状態は呼び出しをまたいで再利用しません。

データ生成に成功すると、`project10_run.json` を保存します（`schema_version=1`、`producer="project10_run"`、`run_id`）。これは一括CLIで作成したrunであることを示すファイルで、全工程の完了を保証するものではありません。失敗時は工程名とエラーを表示し、作成済みの成果物・マーカーを残して停止します。その実行で使用した一時領域とロックだけを削除します。

#### 既存成果物を検証して再利用する

同じ設定・コード・環境で欠落した工程を実行するには、次のコマンドを実行し、既存runのIDを入力します。Windowsは `.\build\dev\project10_run.exe --reuse-existing --png` です。

```sh
./build/dev/project10_run --reuse-existing --png
```

対象は、一括CLIが生成した、シンボリックリンクではないrunディレクトリです。既存のv1マーカーをそのまま使用できます。マーカー・設定スナップショット・生成した4つのCSVが揃い、現在の `configs/run_XXXX/config.json` と保存済み設定の内容がJSONとして一致している必要があります。キーの順序や空白の差は許容しますが、未使用項目やシードを変更した場合も再利用できません。生成が途中で終わったrunやマーカーのないrunは対象外です。新しいrun IDを使ってください。

再利用前に、共通のCSV読み込みでヘッダー・ID・対戦数・期間・評価時点・全ペア・重複・欠落・非有限値を検証します。各ラウンドの重複対戦者と潜在能力CSVも検査し、正解勝率を既存のプロビット関数と絶対誤差 `1e-12` 以内で照合します。予測は共通MSE評価へ通し、保存済みMSEと再計算値を `abs(保存値−再計算値) <= 1e-12 + 1e-10 * abs(再計算値)` で照合します。この小さな絶対・相対許容差は浮動小数点の丸め差のためで、統計的な同等性を判定する値ではありません。既存のCSVやマーカーのシンボリックリンクは拒否します。ハードリンクは読み取りだけなら再利用できます。

有効な予測・MSEは保存し直さず、不足した予測・MSEだけを順に生成します。予測があれば評価だけを実行でき、4手法すべてが揃っていれば推定器を起動しません。MSEだけがあり対応する予測がない場合や、壊れた既存ファイルがある場合はエラーにし、自動削除・再計算はしません。共通入力・予測・MSEの検査は新しい工程を始める前に行います。

既存グラフは、`plot.gp` の数値・描画条件の一致とSVG／PNGのファイル形式の先頭部分を確認して再利用します。画像全体の内容を照合する検査ではありません。利用できるグラフが揃っていればgnuplotも起動しません。PNG追加や壊れたグラフの描き直しは、既存図を残し、次のように別名を明示してください。

```sh
./build/dev/project10_run --reuse-existing --png --name graphs-v2
```

グラフの検査・生成は全手法の評価後に行うため、その時点で失敗した場合も今回追加した予測・MSEは残ります。異常終了で残ったロックの自動解除、工程の巻き戻し、履歴管理は実装していません。

v1マーカーには入力ハッシュ・コミット・環境の記録がありません。検査は形式と成果物間の整合性を確認するもので、保存済み予測を当該コード・設定・シードから生成したことまでは証明できません。同じコード・環境のrunであることは利用者が確認し、変更した条件での正式実験は新しいrun IDで実行してください。

### 6手法の一括実行（固定参照）

[PR #28](https://github.com/Project-Programming-2026/Project10/pull/28)で更新したranked Glicko-2を、一括CLIから実行できます。`--all-methods`を指定すると、データを1回生成し、Elo・Glicko・Glicko-2・TrueSkill・Advantage-Elo・ranked Glicko-2の予測とMSEを計算した後、6手法の曲線を重ねたSVG／PNGを生成します。このオプションを省略した通常実行では、既存の4手法を使います。

ranked Glicko-2は、別シードで生成された固定の`samples/glicko_baseline/glicko2_rating.csv`を使います。評価run自身のGlicko-2最終レートは参照しません。固定分布は1,000人・各200対戦・先手有利なしのrun 3601に対応し、出典・設定・SHA-256は[固定参照の説明](samples/glicko_baseline/README.md)に記載しています。参照用の学習を追加で使う手法であることを、比較条件として明記してください。

新しい実行用設定[configs/run_0008/config.json](configs/run_0008/config.json)を用意しています。1,000人・各200対戦、期間・評価間隔10、先手有利なしです。既存run_0000〜0007を上書きせず、新しいrun_0008へ保存します。設定値は実行例であり、推奨値や調整済みの最終研究条件ではありません。

リポジトリ直下で次を実行します。gnuplotも必要です。

```sh
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/dev --parallel 4
printf '8\n' | ./build/dev/project10_run --all-methods --png
```

PowerShellでは`"8" | .\build\dev\project10_run.exe --all-methods --png`です。出力は`runs/run_0008/`、図は`graphs/mse.svg`・`graphs/mse.png`です。`--png`を省略するとSVGのみ生成します。

| 手法の指定名 | 予測CSV | MSE CSV |
| --- | --- | --- |
| `AdvantageElo` | `advantage_elo.csv` | `advantage_elo_mse.csv` |
| `rankedGlicko2` | `ranked_glicko2.csv` | `ranked_glicko2_mse.csv` |

既存4手法と上記2手法を`files.predictions`・`files.mse`に指定します。データ生成前に全設定と固定分布を検査し、CSVのヘッダー、値の有限性、件数と参照設定の人数との一致を確認します。分布の学習人数と評価人数は異なっていてもかまいません。評価用のrun IDと、能力・対戦組み合わせ・勝敗の各シードには、参照元の対応する値とは異なる値が必要です。

- 手法の更新式・予測式は既存PRのものを使います。通常S0のAdvantage-Eloは履歴のAを条件側として更新し、全ペア予測は`0.5 * (p(z=+1) + p(z=-1))`とします。生成モデル・既存MSEの定義は今回変更していません。
- 固定参照の設定とCSVを`ranked_reference/glicko_baseline/`へ保存します。推定器専用の作業ディレクトリでは、ranked Glicko-2が参照する相対パス`samples/glicko_baseline/glicko2_rating.csv`に、そのCSVを配置します。推定器へ潜在能力・正解勝率・参照元の完全な生成設定は渡しません。
- 個別実行はリポジトリ直下の`project10_predict 8 rankedGlicko2`も利用できます。固定参照CSVが必要で、同じrun内の`glicko2_rating.csv`は使いません。既存予測CSVがある場合は上書きしません。
- グラフのタイトル・凡例に固定参照の利用を明示します。標準Glicko-2自身の最終レートCSVも補助成果物として保存しますが、rankedの入力には使いません。

中断後の同一条件の再利用は次のコマンドです。

```sh
printf '8\n' | ./build/dev/project10_run --all-methods --reuse-existing --png
```

固定参照を使う6手法モードは、マーカーの`mode=six_method_fixed_reference_v1`で識別します。再利用時はrun内に保存した固定参照を使うため、元の`samples/`が移動・更新されても参照分布は変わりません。形式・設定・MSEなどに加えて、保存済みの固定参照も検査します。旧`six_method_smoke_v1`や参照用runを個別に指定した旧方式の成果物は、新モードでは再利用できません。旧オプション`--ranked-reference-run`も使用できません。参照方式を変更する実験には新しいrun IDを使ってください。

WSL2 UbuntuのC++17 DebugでCTest全37件が成功しました。8人・各20対戦のデータと、PR #28で追加された1,000人分の固定分布を使っています。6手法の一括実行、個別CLIとのCSVの一致、SVG／PNGの生成、推定器への入力の分離、ロック、保存済み最終レートの保護を確認しました。成果物の再利用、不足分の再生成、不正な分布での実行を拒否する処理も確認しています。固定参照方式でのrun_0008の大規模実験と、追加機能のWindows／MSVCでの動作は未検証です。

### 先手有利あり／なしの比較実験

`--comparison`を指定すると、先手・後手を無作為に割り当てたデータを生成し、条件付きMSEとElo・Advantage-Eloの対戦前Log Loss・Brierスコアで評価します。単独では5手法を実行し、`--all-methods`を併用すると固定参照を使うranked Glicko-2が加わり、6手法になります。

先手有利ありの実行用設定は[configs/run_0009/config.json](configs/run_0009/config.json)です。run_0008と同じ1,000人・200対戦、能力・組合せ・勝敗の3シードを使い、潜在能力の単位で有利幅1を加えます。同じ能力なら先手の真の勝率は約76%、後手は約24%です。条件割当のシードは2026102812、Advantage-Eloの初期条件効果0・学習率1を明示しています。

```sh
printf '9\n' | ./build/dev/project10_run --comparison --all-methods --png
```

run_0008では先手・後手の予測勝率を平均して評価し、run_0009では先手・後手それぞれの条件付き勝率を評価します。そのため、両runのAdvantage-EloのMSEには予測対象の違いも含まれます。同じrun内での手法間比較と、条件を変えたrun間の比較を区別してください。

```sh
# 新しいrun IDに対応するcomparison設定を用意してから、対話入力でIDを指定する。
./build/dev/project10_run --comparison --all-methods --png
```

`comparison`設定と生成モデル・評価式は今回変更していません。既存のrun_0004〜0007は旧方式の成果物として保持し、参照方式の変更を混在させません。新しい設定は新しいrun IDへ保存してください。旧`--ranked-reference-run ID`は使いません。

条件付き評価の出力は`graphs/mse.svg`・`online_log_loss.svg`・`online_brier.svg`です。`--png`ではPNGも生成します。`--reuse-existing`は同一モード・設定・固定参照の整合性を確認します。

**先手情報を使うAdvantage-Eloと、別のデータで学習した固定分布を使うranked Glicko-2では、利用する情報が他手法と異なります。** 6手法を一括実行しても、同じ情報・学習予算での比較にはなりません。固定参照は先手有利なしで学習した分布であり、S1では参照用データと評価用データの生成条件も異なります。S1の結果を、同一条件における6手法の優劣を示すものとして扱わないでください。評価式・CSV仕様・制約は[比較実験の基盤](docs/comparison.md)を参照してください。

### MSEの比較グラフ生成

以下は既存の単一runモードです。任意のMSE CSVを複数指定する操作は[ファイル指定モード](docs/csv-comparison.md)を参照してください。

`project10_plot` は生成・評価とは独立したC++17のコマンドです。ビルドには追加ライブラリ不要で、描画時だけ **gnuplot 5.4以降（`svg`端末、PNG使用時は`pngcairo`端末）** が必要です。Python・GUI・画面表示は使いません。技術比較、ライセンスと検証環境は [描画方式の選定](docs/plotting.md) を参照してください。

WSL2 Ubuntuでは `sudo apt install gnuplot-nox`、MSYS2 UCRT64では `pacman -S mingw-w64-ucrt-x86_64-gnuplot` で導入します。`gnuplot --version` で確認してください。オフライン環境では実行ファイルとその依存を事前に用意します。CMake構成・ビルド中には取得しません。通常のCMakeビルド手順で `project10_plot` も生成されます。

リポジトリ直下で起動し、run IDを標準入力へ入力します。

```sh
./build/dev/project10_plot --png
# Enter run ID: に対象runのIDを入力
```

Windows（PowerShell）の例です。

```powershell
.\build\dev\project10_plot.exe --png
# Enter run ID: に対象runのIDを入力
```

入力は `runs/run_XXXX/config.json` の `files.mse` に記載された `Elo`・`Glicko`・`Glicko2`・`TrueSkill`・`AdvantageElo`・`rankedGlicko2` のCSVです。生成器・予測器・正解勝率は不要です。run直下の英数字・`_`・`-`・`.`からなる `.csv` 名を受け付け、パス・`..`・重複名は拒否します。設定にない手法・存在しないファイルは理由を表示して省略します。存在する不正なCSVは省略せずエラーにし、1手法もなければ停止します。

ヘッダーは `run_id,matches_per_player,mse`、LF・CRLF、任意の行順に対応します。run IDの一致、正の評価間隔の倍数、総対戦数以内、評価時点の重複・欠落、MSEが0〜1の有限値であることを検証します。全手法で設定上の全評価時点が必要です。例として総対戦数25・間隔10なら10・20を要求し、一部手法だけ20が欠けた場合も、比較条件の不一致として停止します。補間・欠落行の除外はしません。

出力構成は次のとおりです。これはパスの例であり、実験結果の例ではありません。

```text
runs/run_XXXX/graphs/
  mse.svg   # 必須、1000×650、凡例・軸ラベル・グリッド付き
  mse.png   # --png指定時のみ
  plot.gp   # 検証済み数値・入力CSV名・描画条件を含む再描画用スクリプト
```

横軸は1人当たりの累積対戦数（0〜設定の総対戦数）です。縦軸は下限を0に固定し、描画する全手法・全評価時点のMSEの最大値に合わせて上限を自動調整します。最大値に10%の余白を取り、1・2・5×10の整数乗の目盛りへ切り上げ、上限はMSEの取り得る最大の1に収めます。例えば最大MSEが約0.042なら縦軸は0〜0.05、全点が0なら0〜0.01です。全手法に同じ軸を使い、データを範囲外へ切り落としません。runごとに上限が変わるため、別runのグラフを比較する際は縦軸の目盛りも確認してください。手法ごとの色・線種・点形は参加手法が減っても変わりません。

既存の `graphs/` は空でも上書きしません。再出力には `--name graphs-v2` のように新しい名前を指定します。名前には英数字・`_`・`-`を使います。gnuplotがPATHにない場合は `--gnuplot /path/to/gnuplot`（Windowsでは `--gnuplot C:/msys64/ucrt64/bin/gnuplot.exe`）で指定できます。起動失敗、非対応端末、描画失敗、画像の未生成はエラーとなり、今回作成した出力だけを片付けます。

自動調整は一括CLIにも共通で適用します。旧版で作成した0〜1固定のグラフはそのまま残し、`project10_plot --png --name graphs-auto` で対象runを指定すると、新しいスケールの図を追加できます。`project10_run --reuse-existing` は旧図との描画条件の不一致を検出するため、その場合も `--name graphs-auto` など未使用の名前を指定してください。

生成・評価と同じrunロックを使います。`plot.gp` は読み込んだ数値を内包するため、元CSVを変更せず再描画できます。再描画する場合も新しい作業ディレクトリにコピーし、そこで `gnuplot -d plot.gp` を実行してください。正式な結果では既存の再現性規約どおりコード・入力ハッシュ・gnuplotの版も別途記録します。複数runの平均・標準偏差・信頼区間は今回の実装範囲外です。

### 共通CSVの共有

各担当が同じ入力を取得できるよう、[samples/run_0001/](samples/run_0001/README.md) に1,000人分の `players.csv` と100,000試合の `matches.csv`、設定・SHA-256・生成来歴をGit管理しています。CSVは合計約1.92MBです。取得後にハッシュを照合し、全手法へこの同じ2つのCSVを行順を保って渡します。正式な比較への採用はチーム確認事項です。

従来のデータも保全し、[共有データの説明](samples/README.md)に沿って `samples/run_0000/` に既存の生成済みデータのコピーを用意しています。プレイヤーIDと潜在能力のCSV、使用した設定、SHA-256をGit管理対象としています。1,000人分のCSVは合計約30KBです。`.gitattributes` で共有CSV・設定の改行変換を抑止し、OSが異なってもハッシュで同一性を確認できるようにしています。

`samples/run_0000/` に含まれるのは、プレイヤーID・潜在能力のCSV、使用した設定とチェックサムです。対戦履歴を含む共通入力は `samples/run_0001/` にあり、同じ `players.csv`・`matches.csv` と行順を利用します。`ground_truth.csv` は生成器の出力に含まれますが、どちらの共有サンプルにも含まれません。サンプルの更新は別途来歴・ハッシュとともに管理します。レーティング手法へ渡すのは、プレイヤーIDと観測した対戦履歴です。潜在能力と真の勝率は生成・評価・検証専用です。TrueSkillは前述の専用CLIで実行できます。

各自の実行結果は `runs/` へ保存し、共有入力のコピーを上書きしません。正式な比較では、使用する共通データを設定・ハッシュとともに固定します。Gitで扱える大きさならデータも管理し、大きい場合はチームの共有ストレージ等へ置いて、取得先・版・ハッシュをリポジトリに記録します。

### 対戦履歴の共有手順

1. 前述の環境構築・実行手順に従い、新しいrun IDの設定を用意します。初期条件なら `num_players=1000`、`matches_per_player=200`、`rating_period_matches_per_player=10` とし、3種類のシード・生成モデル・環境を記録します。既存の正式な結果は上書きしません。
2. ビルドした `project10` またはWindowsのbatを起動し、そのrun IDを入力します。生成された `runs/run_XXXX/` の設定と4つのCSVを1試行のデータ一式として保管します。
3. 全手法に渡すのは、同じ一式から取得した `players.csv` と `matches.csv` だけです。行順を変更せず、`latent_parameters.csv` と `ground_truth.csv` は生成・評価担当側で保管します。TrueSkillはこの共通入力から予測CSVを出力できます。
4. `config.json`・4つのCSVのSHA-256、コードのコミットIDと未コミット差分、生成コマンド・環境を記録し、既存データを置換しない新しい共有先へ配置します。各担当は共有先から同じ版を取得し、ハッシュを照合します。再生成は同じ環境でもコード・設定が揃っている必要があり、標準ライブラリの異なる環境では同じ乱数列を保証しません。

PowerShellでは、生成後に次のようにハッシュを表示できます。ここでは新規に用意したrun IDを `0001` としています。

```powershell
Get-FileHash .\runs\run_0001\config.json, .\runs\run_0001\players.csv, .\runs\run_0001\latent_parameters.csv, .\runs\run_0001\ground_truth.csv, .\runs\run_0001\matches.csv -Algorithm SHA256
```

`samples/run_0000/` は従来のサンプルのまま保全し、新しい共通入力を `samples/run_0001/` に追加しました。Git取得だけで全員が同じ履歴を使えるよう、約1.92MBのCSVを1組だけ管理します。生成元は固定コミット `b06954593b46d839cb5a2d6608257be33024b05e` で、別領域からの2回の生成で一致を確認しました。評価用の潜在能力・真の勝率CSVはこの入力セットに含めず、[来歴](samples/run_0001/README.md)へ再生成手順と照合用ハッシュを記録しています。正式な比較の共有先・採用データはチームで確認してください。以降のデータ追加も新しいIDへ配置し、容量・来歴・ハッシュを記録します。

### テスト

一括実行の `batch_contract` は、個別CLIと生成・予測・MSEのCSVが一致すること、推定器の入力分離、全工程のロック保持、識別マーカー、空白入りパス、既存run・他者のロックの保護、描画や子プロセスの失敗後の状態を確認します。`batch_render` は本物のgnuplotでSVG・PNGまで実行し、見つからなければスキップします。2026-10-23にWSL2 Ubuntu・GCC 15.2.0・CMake 4.2.3・Ninja 1.13.2・gnuplot 6.0.2で全27件成功、Windows・MSYS2 UCRT64・GCC 15.2.0・同版CMake/Ninja・gnuplot 6.0.1で26件成功・シンボリックリンク権限による1件スキップを確認しました。追加の一括実行2件は両環境で成功しています。Visual Studioは未検証です。

再利用のテストとして `reuse_contract`・`reuse_render`・`reuse_links` を追加しました。すべての成果物がある場合、一部が欠けている場合、データ生成だけが完了した場合の再利用や、予測だけがある場合の評価を確認します。外部プログラムを起動しない再利用、成果物のハッシュが変わらないこと、手計算値を使ったMSEの許容誤差内外の判定、不正な設定・マーカー・入力・予測・MSE・画像・スクリプトでの処理停止、リンクとロックの保護も検証します。gnuplotでの描画とリンク保護は別のテストにし、必要なプログラムや権限がない場合にスキップしても、他の検証は実行します。2026-10-23に同じLinux環境で全30件成功、同じWindows環境で28件成功・リンク作成権限による2件スキップを確認しました（Windowsの新規リンク確認は権限エラーの判定を修正して再実行）。一括実行機能の検証時に作成した40人・各200対戦のrunもビルド領域に複製しました。すべての成果物の再利用と、欠落させたGlicko-2の成果物の生成を行い、CSV・SVG・PNG・スクリプトのSHA-256が元と一致することを確認しました。リポジトリ直下の設定・実験結果は変更していません。Visual Studioでの動作と画像全体の内容の照合は未検証です。

最低対応版のCMake 3.20.6でも、同じLinux環境でDebugビルドと全30件のCTest成功を確認しました。一括実行の結合テスト内の実行ファイル複製は、3.21以降で追加された `file(COPY_FILE)` から `configure_file(... COPYONLY)` へ置き換えています。このテストはLinux・CMake 4.2.3とWindows・CMake 4.2.3でも再実行して成功しています。

生成の既存14件に加え、MSEの単体・CSV確認とCLI確認を実行します。手計算例（許容絶対誤差 `1e-12`）、正解一致時のMSE=0、評価時点と行順、1,000人・499,500ペア、不正入力、各手法のファイル対応、保存済み設定の利用、上書き拒否・排他を検証します。テスト用の予測値は各手法の実験結果ではありません。

共通サービスの直接呼び出しを確認する `run_services` も追加しています。確認コールバック未指定時の拒否、確認中の生成・評価による同じロックの取得拒否、コールバック例外時の解放、全出力先の事前検査、評価失敗時の未出力、既存MSEの保護を検証します。2026-10-22にDebugビルドをWSL2 Ubuntu 26.04.1・GCC 15.2.0・CMake 4.2.3・Ninja 1.13.2で実行し、全17件のCTestが成功しました。同じ変更をWindows・MSYS2 UCRT64（GCC 15.2.0、同版CMake・Ninja）でも確認し、16件成功・シンボリックリンク作成権限による1件スキップでした。Visual Studioは未検証です。

切り出し前の `origin/main`（`ffb94cf`）と変更後のLinux実行ファイルを既存のCLI結合テスト全14ケースで比較し、終了コード・標準出力・標準エラー・出力ファイルのSHA-256が一致しました。
描画用に `plot_csv_unit`（CSVの値・形式・評価時点）、`plot_contract`（CLI・手法の省略・4手法の描画・出力保護・失敗時の処理）、`plot_render`（gnuplotによるSVG・PNGの生成）の3件を追加しています。`plot_contract` の代替プログラムでは、描画処理の呼び出しや失敗時の処理を検証します。実際に画像を描画できるかは `plot_render` で確認し、CMakeの構成時にgnuplotが見つからなければ **Skipped** になります。後から導入した場合はCMakeを再構成してください。テスト用の値・画像はビルド内の専用領域にだけ保存します。

2026-10-22にWSL2 Ubuntu・GCC 15.2.0・gnuplot 6.0.2で全19件成功、Windows・MSYS2 UCRT64・GCC 15.2.0・gnuplot 6.0.1で18件成功・リンク権限による既存1件のスキップを確認しました。描画の3件は両環境ですべて成功しています。条件と未検証範囲は [検証記録](docs/plotting.md#検証記録) を参照してください。

生成の既存14件に加え、MSEの単体・CSV確認とCLI確認を実行します。手計算例（許容絶対誤差 `1e-12`）、正解一致時のMSE=0、評価時点と行順、1,000人・499,500ペア、不正入力、各手法のファイル対応、保存済み設定の利用、上書き拒否・排他を検証します。テスト用の予測値は各手法の実験結果ではありません。MSE追加時のDebugビルドと全16件のCTestはLinux・GCC 15.2.0・Unix Makefilesで確認しており、最新のWindowsを含む確認結果は前段の記録を参照してください。

生成処理は単体確認と13種類のCLI結合確認で検証します。JSON設定の読み込み、重複キーや不正なID・設定の拒否、CSVヘッダー・人数・IDの一意性、潜在能力の有限性、同一シードの再現性、出力先を検証します。上書きは拒否・空欄・入力終了で既存ファイルを保護し、`y`・`Y` で変更した設定が反映され、無関係なファイルが残ることを確認します。勝率計算は等能力で0.5、能力差1・標準偏差1で約0.76025、勝敗方向の反転、確率の範囲、不正入力、極端な有限値を確認します。`ground_truth.csv` は8人でヘッダーを含む29行、全28ペアの重複・欠落がないことを確認し、再現性・上書き確認の照合対象にも含めます。対戦生成は8人・5ラウンド・2ラウンド1期間で、各人の対戦数、各ラウンドの重複・欠落、自己対戦、連続ID、期間境界と端数、勝敗の0/1を確認します。シードごとの役割と再現性も検証します。加えて依頼された初期条件の1,000人・200ラウンドを単体とCLIで実行し、100,000試合・20期間を確認します。

未対応モデルの拒否、全出力先の事前検査、使用中runの拒否とロック解除も検証します。ハードリンクのテストでは、5つの出力先それぞれをrun外のファイルへのハードリンクに置き換え、上書きを承認しても共有するデータと他の出力が変わらないことをハッシュで確認します。シンボリックリンクの参照先の保全は専用テストで確認しますが、Windowsでリンク作成権限がない場合はそのテストだけをスキップとして明示します。スキップはリンク保全を検証済みという意味ではありません。

テストごとに `build/dev/test-work/` 以下へ専用ディレクトリを作成し、その中の `configs/` と `runs/` を使用します。リポジトリ直下の設定・結果は変更しません。テスト出力は調査用に残り、Git管理対象から除外されます。

### 担当機能の追加先とGit管理

| 責務 | 今後追加する際の配置規則 |
| --- | --- |
| データ生成・マッチング | 実装は `src/simulation/`、公開ヘッダーは `include/project10/simulation/` |
| レーティング・勝率予測 | 実装は `src/ratings/`、公開ヘッダーは `include/project10/ratings/` |
| MSE・複数試行の集計 | 実装は `src/evaluation/`、公開ヘッダーは `include/project10/evaluation/` |
| JSON・共有するCSV入出力 | 実装は `src/io/`、公開ヘッダーは `include/project10/io/` |
| テスト・グラフ生成 | テストは `tests/`、C++の描画は `src/evaluation/plot.cpp`・`include/project10/evaluation/plot.hpp` |

この表の未実装領域のディレクトリは、実際のファイル追加時に作成します。各担当は小さな処理単位で実装し、共通利用する操作のみをヘッダーで公開します。`players.cpp`、`latent_parameters.cpp` は生成処理を担当し、`generatePlayers(int)` はIDの配列、`generateLatentParameters(...)` は潜在能力の配列を返します。`probit.cpp` の `calculateWinProbability(...)` は2人の潜在能力とパフォーマンス標準偏差から真の勝率を返します。`win_probability.cpp` の `winProbability()` はモデルを切り替え、通常・条件付きの真の勝率を返します。公開型とAPIは `simulation/win_probability.hpp` にあります。`matches.cpp` の `generateMatches(...)` は対戦履歴の配列を返し、潜在能力・正解勝率は履歴に含めません。CSV出力は `io/csv.hpp` の `writePlayers`・`writeLatentParameters`・`writeGroundTruth`・`writeMatches` が担当し、`main.cpp` で接続します。

レーティング本体へ正解情報が混入しない境界を維持し、各手法の出力は共通の評価処理へ渡します。提案手法は `ratings`、マッチングの変更は `simulation` に追加し、比較対象・対戦履歴への影響を記録します。

追加する `.cpp` は `CMakeLists.txt` の適切なターゲットへ明示的に登録し、実行の統括は `main.cpp` に置きます。`.editorconfig` に従い、C++は半角スペース2文字でインデントします。既存コードの命名は目的と無関係に変更しません。

ビルド生成物は `build/` などのビルド領域へまとめます。外部ライブラリのファイルを誤って除外しないよう、拡張子によるC++生成物の一律除外は行いません。ルートの既知の実行ファイルのみ個別に除外しています。

ソース・ヘッダー・設定・共有サンプル・テスト・ビルド設定・文書・同梱依存はGit管理対象です。`runs/`、ビルド領域、ルートにある既知の実行ファイル、IDEのローカル設定、Pythonキャッシュは `.gitignore` で除外します。CSV全体を除外する規則は設けず、共有CSVは `samples/` で管理します。すでに追跡されているファイルには `.gitignore` は遡及しないため、作業前から存在する削除・移動差分は別途確認してください。

<a id="development"></a>

## 開発体制・進め方

議事録、担当・期限、意思決定は[チーム開発ハブ](https://app.notion.com/p/3d8751d0ef6d81c6944ad100e7eb5e69)で管理します。全員がプログラミングに関与し、担当箇所の理論・処理・結果を説明できるようにします。生成AIは補助として利用し、出力の妥当性は担当者が確認します。

開発は、データ生成・実験統括、各レーティング手法、共通の評価処理、可視化、結合テストに分担します。担当者の情報は議事録・タスクで管理し、この文書には本名を記載しません。第7回会議の担当表には「未決定」と決定事項の表記が混在し、共通のMSE集計、結合テスト、提案手法には未記入項目もあるため、担当とレビュー担当は着手前に確認してください。

`main` へ直接変更せず、作業ブランチからPRを作成します。PRは原則1つの目的に絞り、タイトルは `種別(任意のスコープ): 日本語の説明` とします。本文に目的・変更内容・検証結果・研究条件への影響を記載し、作成者以外の承認と必要な検証が揃ってからマージします。重要な仕様・比較条件・スコープの変更はチームで合意します。PRの粒度、本文の必須項目、レビュー・マージ条件は[AGENTS.mdのPR規則](AGENTS.md#プルリクエスト)を参照してください。

授業日程は中間発表②が2026-11-04・11-06、最終発表が2026-12-16・12-18です。第7回会議には10月21日の初期比較と提案v0の検討、その後の試作・結合の目標が記載されていますが、目標日は達成済みという意味ではありません。マイルストーンにも案の表記が残るため、進捗と変更はNotionで確認してください。

### PRタイトルの書き方

PRのタイトルとコミットメッセージは `type(scope): 日本語の説明` の形式で書きます。

- **`type`（必須）**：変更の種類です。「機能追加か、不具合修正か、文書の更新か」を表します。下表から選びます。
- **`scope`（任意）**：変更対象の機能・領域です。例えば `elo`、`glicko2`、`simulation`（データ生成）、`evaluation`（評価処理）など、対象が分かる短い名前を使います。担当者名やブランチ名ではありません。適切な範囲を絞れない場合は、括弧ごと省略します。
- **説明（必須）**：何を追加・修正するかを日本語で簡潔に書きます。コロンの後ろには半角スペースを入れます。

| type | 意味・使う場面 |
| --- | --- |
| `feat` | 新しい機能を追加する |
| `fix` | 不具合や誤った動作を修正する |
| `docs` | READMEなどの文書を追加・更新する |
| `style` | 空白・整形など、動作を変えない表記を修正する |
| `refactor` | 機能や動作を変えずにコードの構造を整理する |
| `perf` | 計算時間・メモリ使用量などの性能を改善する |
| `test` | テストを追加・修正する |
| `build` | ビルド設定や依存関係を変更する |
| `ci` | CIの設定や自動検査を変更する |
| `chore` | 上記に当てはまらない保守作業を行う |
| `revert` | 過去の変更を取り消す |

例えば `feat(elo): 対戦結果によるレート更新を追加` は、種類が「機能追加」、対象が「Elo」です。`docs: 初期実験の条件を明記` は、対象の括弧を省略した文書更新です。研究条件や推定結果が変わる変更を、動作不変を意味する `style` や `refactor` として扱わないでください。

### PR本文のテンプレート

PR本文は[テンプレート](.github/PULL_REQUEST_TEMPLATE.md)に沿って、概要・背景・変更内容・検証・研究条件への影響・チェック項目・未解決事項を記入します。関連するIssueやタスクも添え、該当しない欄には「なし」または理由を書いてください。コマンドや実験条件を記載するだけでなく、実際の確認結果を示します。

テンプレートがデフォルトブランチにマージされると、GitHubの新規PR作成画面で本文に自動表示されます。導入する最初のPRや、自動挿入されない作成方法では、ファイルの内容を本文へコピーして使ってください。詳細は[GitHubの公式説明](https://docs.github.com/en/communities/using-templates-to-encourage-useful-issues-and-pull-requests/creating-a-pull-request-template-for-your-repository)を参照してください。

## 参照資料

- [実装の参考資料と採用範囲](docs/references.md)：CSV・JSON入出力の参考記事。
- [共有サンプルの生成来歴と再現確認](docs/samples/run_0000-provenance.md)。

- [チーム開発ハブ](https://app.notion.com/p/3d8751d0ef6d81c6944ad100e7eb5e69)：目的・運営原則・日程。閲覧には権限が必要な場合があります。
- [議事録一覧](https://app.notion.com/p/a9064da39924434d8c17ee3f8e96691f)：研究方針と意思決定の履歴。
- [第6回会議（2026-10-14）](https://app.notion.com/p/3f4751d0ef6d803db4dff130a8f93964)：初期モデルの検討、ゲーム設計が評価を左右する懸念。
- [第7回会議（2026-10-16）](https://app.notion.com/p/3f9751d0ef6d80638dc5defdc6a09deb)：初期実験条件・言語・分担・入出力例。本文の案と決定欄を区別して参照します。
- 配布資料「プロジェクト実験 ガイダンス」（2026-09-11）：授業の目的、全員の実装参加、コア機能の重視、生成AIの利用方針。本リポジトリには同梱していません。
