# P0・全手法の固定履歴比較

`project10_run --experiment p0` は、現行 NeuralSkill Probit、Integrated fixed・adaptive・zero-start、先手効果付き TrueSkill の5手法を実行します。`--experiment all` は、互換確認用の2プロファイルを含む17通りを実行します。各 run で対戦履歴を1回生成し、各手法の同じ予測CSVを MSE と順位距離の評価に使います。[統合レーティング仕様書 v1.0](https://app.notion.com/p/42b751d0ef6d81c99549d59c495e0554)・[第17回会議](https://app.notion.com/p/42b751d0ef6d80f6af65d4e2580c399f)

| 手法・プロファイル | モード | 試合前予測 |
| --- | --- | --- |
| Elo、Advantage-Elo | all | 両手法の既存共通ログを採点 |
| Glicko、Glicko-2、TrueSkill、Ranked Glicko-2 | all | 未対応 |
| 先手効果付き TrueSkill（#53） | p0 / all | 対応 |
| NeuralSkill Probit（#54、pair・単位重み） | p0 / all | 対応 |
| NeuralSkill Logistic、RankNet | all | 対応 |
| Integrated fixed、adaptive、zero-start | p0 / all | 対応 |
| Integrated cold、hidden | all | 対応 |
| Integrated reference-compat、cold-compat | all | 対応。互換確認用のCSVと指標を保存 |

`all` の比較図・集計は15手法を掲載します。互換確認用の出力は各 run の `methods/` に保存します。Fisher scoring と参照初期分散は担当モジュールがあり、現行の固定履歴比較 CLI で利用できるモデル設定はありません。初期分散調整 CLI の #71 は保留です。探索付きマッチングは個別の閉ループ実験に使います。NeuralSkill の局所伝播・重み付けは個別 CLI の実験設定で、今回の学習型手法には pair・単位重みを採用しました。Advantage-Elo は既存の既定設定である FixedStep、初期値0、学習率1を使います。[Integrated プロファイル](integrated_rating.md)・[NeuralSkill の設定](neuralskill.md)・[条件付き評価](comparison.md)

## 実験設定

| プリセット | 人数・1人当たり対戦数 | 集団と履歴 |
| --- | --- | --- |
| `smoke` | 8人・20試合 | 学習1、開発1、評価1集団の4履歴 |
| `pilot` | 100人・200試合 | 学習1、開発1、評価1集団の4履歴 |
| `formal` | 100人・200試合 | 学習1、開発1、評価5集団の20履歴 |

すべてのプリセットで更新期間・評価間隔は10ラウンド、能力分布は N(0,1) です。学習用と開発用はそれぞれ独立した S1・ランダム履歴です。評価では各集団に S0（B=0）と S1（B=1）、`uniform_random` と `glicko2_skill` を組み合わせ、S0でも先後ラベルを保存します。各条件では全手法が対戦履歴を共有します。正式設定のシードは `2026120400 + 10*s + k` です。学習は `s=0`、開発は `s=1`、評価は `s=11..15`。能力・マッチング・勝敗・先後にそれぞれ `k=1..4` を割り当て、同一集団の4条件で同じ組を使います。`smoke` と `pilot` はシードにそれぞれ10,000、20,000を加えています。

既存の Probit 生成式は `Φ((θA − θB + zB) / (√2 × performance_std))` です。既定値 `performance_std=1` は各選手のパフォーマンス標準偏差が1という従来条件に対応し、試合での差分の雑音標準偏差は √2 になります。仕様書第8節の「試合雑音標準偏差1」を差分の尺度として採用する場合は、設定作成時に `--performance-std 0.7071067811865476` を指定します。正式評価の開封前に採用する尺度を記録してください。[第7回会議](https://app.notion.com/p/3f9751d0ef6d80638dc5defdc6a09deb)・[勝率生成モデル](win-models.md)

ロジスティック生成の結果を作る場合は、新しい開始run IDで `--prepare-experiment formal 9500 --logistic-scale 0.7796968012336761` を実行します。この尺度は `performance_std=1` のプロビットと雑音差分の分散を揃えた値です。学習・開発・評価はロジスティック生成で行い、同じ集団番号にはプロビットと同じシード組を割り当てます。学習する推定器とグラフに載せる手法はプロビット生成の比較と共通です。[尺度の換算](win-models.md)

### モデルと評価の記録

学習用モデルは S1 の独立集団で作り、S0・S1・両マッチング方式で共有します。Integrated の学習ありプロファイルと現行 NeuralSkill Probit は共通の Probit JSON を読みます。Logistic と RankNet は同じ学習履歴でそれぞれを学習します。Ranked Glicko-2 は [PR #28 の固定参照分布](../samples/glicko_baseline/README.md)を使用します。推定器には推定用設定、選手ID、共通履歴、必要に応じて先後ラベルと学習済みモデルを渡します。集団ID・能力シード・履歴の SHA-256 を記録し、推定器に渡すコピーも照合します。開発用 run の結果を確認してから正式評価を開封し、学習済みモデルと設定を固定します。

主指標は全ペア・両先後を等重みとする条件付き MSE です。先後を見ない手法では両条件に同じ勝率を当てます。先後平均 MSE は、予測と真値をそれぞれ先後で平均した後に計算します。先後を見ない手法の理論下限は真値の先後差の二乗の4分の1を全ペアで平均します。10、50、100、200試合時点を含む全チェックポイントの結果を保存します。

順位は、先後を等重みとした各選手の期待勝利数から求めます。主な順位指標は正規化重み付き Kendall 距離です。Kendall 距離と重み付き Kendall 距離も保存します。潜在能力が全員同じ場合は、正規化重み付き距離だけを `NA` とし、manifest と描画に理由を残します。試合前 Log Loss・Brier Score は各時点までの累積平均です。Elo・Advantage-Elo のログでは対戦IDと勝敗を照合します。NeuralSkill、RankNet、先手効果付き TrueSkill、Integrated のログでは対戦ID・選手・先後を照合します。確率の数値安定化は既存 Elo 系ログの採点規則を用い、先手効果付き TrueSkill では対数に取る確率の下限に `double` の最小正規値を使います。

## Windows PowerShell

Visual Studio 2022 の「Developer PowerShell for VS 2022」から、新規の Git チェックアウトまたは該当ブランチの作業ツリーで実行します。CMake 3.20以上、Ninja、gnuplot が PATH に必要です。CUDA Toolkit が利用できる場合、Logistic と RankNet の学習は CUDA を自動選択します。Probit の学習・評価・描画は CPU を使います。

### Release ビルド

実験用 CLI が入ったコミットをチェックアウトし、リポジトリのルートで実行します。再開に備えて、使用したコミットとビルドを保存してください。

```powershell
$ErrorActionPreference = 'Stop'
function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed ($LASTEXITCODE)" }
}
$Gnuplot = (Get-Command gnuplot -CommandType Application).Source
Invoke-Checked 'cmake' @('-S', '.', '-B', 'build/experiment', '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', '-DPROJECT10_ENABLE_INTEGRATED=ON', '-DPROJECT10_ENABLE_CUDA=ON',
    '-DPROJECT10_ENABLE_INTEGRATED_SIDE=ON', '-DPROJECT10_ENABLE_INTEGRATED_MATCHING=ON')
Invoke-Checked 'cmake' @('--build', 'build/experiment', '--parallel', '6')
Invoke-Checked 'ctest' @('--test-dir', 'build/experiment', '--output-on-failure')
$RunExe = (Resolve-Path '.\build\experiment\project10_run.exe').Path
function Invoke-ExperimentRun([int]$Id, [string[]]$Arguments) {
    "$Id" | & $RunExe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Run $Id failed ($LASTEXITCODE)" }
}
```

### 8人・20ラウンドの疎通試験

`$Smoke` から6個の連番に空きがある状態で実行します。S0・S1 のランダムとスキルマッチ、開発用 run、集計まで確認します。

```powershell
$Smoke = 9300
Invoke-Checked $RunExe @('--prepare-experiment', 'smoke', "$Smoke")
$SmokeArgs = @('--experiment', 'all', '--reuse-existing', '--jobs', '4', '--png', '--gnuplot', $Gnuplot)
foreach ($id in (($Smoke + 1)..($Smoke + 5))) { Invoke-ExperimentRun $id $SmokeArgs }
Invoke-Checked $RunExe @('--summarize-experiment', "$Smoke", '--png', '--gnuplot', $Gnuplot)
Get-ChildItem ".\runs\experiments\run_$Smoke"
```

### 正式実験の設定、学習、開発

`$Formal` から22個の連番を確保します。`$Mode = 'p0'` を指定すると各 run は必須5手法を実行します。`--experiment train` は3モデルを事前学習します。P0の比較に必要な Probit は、各 run の初回起動時にも準備できます。

```powershell
$Formal = 9400
$Mode = 'all'
$PerformanceStd = '1'
Invoke-Checked $RunExe @('--prepare-experiment', 'formal', "$Formal", '--performance-std', $PerformanceStd)
Invoke-ExperimentRun $Formal @('--experiment', 'train')
$RunArgs = @('--experiment', $Mode, '--reuse-existing', '--jobs', '4', '--png', '--gnuplot', $Gnuplot)
Invoke-ExperimentRun ($Formal + 1) $RunArgs
Get-Content ".\runs\run_$($Formal + 1)\manifest.json" -Raw | ConvertFrom-Json |
    Select-Object identity, mode, elapsed_seconds
```

### S0・S1の最終20履歴と集計

S0、S1 ごとに5集団×2マッチング方式を実行します。それぞれの配列の最初の要素が先頭集団のランダム履歴です。正式評価の条件とモデルを確認した時点で実行します。

```powershell
$S0 = @(0..4 | ForEach-Object { ($Formal + 2 + 4 * $_); ($Formal + 3 + 4 * $_) })
$S1 = @(0..4 | ForEach-Object { ($Formal + 4 + 4 * $_); ($Formal + 5 + 4 * $_) })
foreach ($id in $S0) { Invoke-ExperimentRun $id $RunArgs }
foreach ($id in $S1) { Invoke-ExperimentRun $id $RunArgs }
Invoke-Checked $RunExe @('--summarize-experiment', "$Formal", '--reuse-existing', '--png', '--gnuplot', $Gnuplot)
Get-ChildItem ".\runs\experiments\run_$Formal"
Import-Csv ".\runs\experiments\run_$Formal\final.csv" |
    Where-Object metric -eq 'conditional_mse' | Format-Table -AutoSize
```

## 出力と再開

| 保存先 | 内容 |
| --- | --- |
| `runs/run_XXXX/` | 共通入力、真値、条件、実行 manifest、利用時は固定参照分布と診断CSV |
| `runs/run_XXXX/frozen_models/`（学習run） | 学習入力の由来、学習器のハッシュ、学習済みJSON、使用した学習デバイス |
| `runs/run_XXXX/methods/<手法>/` | 予測CSV、評価CSV、対応手法の試合前ログや先手効果・周辺分布の推移 |
| `runs/run_XXXX/graphs/` | 累積対戦数を横軸にした比較図、先手効果・マッチング診断の図 |
| `runs/experiments/run_XXXX/`（開始run ID） | `final.csv`、全時点の `summary.csv`、対応差の `paired.csv`・`paired_by_cohort.csv`、条件別の比較図 |

条件別に集団平均、標本標準偏差、参考95% t区間を保存します。対応差は集団ごとの候補値から基準値を引いた値で、負の差を改善と数えます。基準は現行 NeuralSkill Probit とし、Adaptive・Zero-start は Integrated fixed との差も出力します。集団が1つの疎通・予備計測では標準偏差と t 区間が `NA` になります。集計図は全手法、P0、既存手法、Integrated の4種類です。

比較 run は、ハッシュ・評価・描画の確認が済んでから公開します。中断後は同じビルドと描画設定で、`--reuse-existing` を付けた比較・集計コマンドを再実行します。検証済み run は再利用し、未完成の run は最初から作り直します。学習が途中で止まった場合は `--experiment train` を同じ学習run IDで再実行すると、完成したモデルを照合して不足分だけを学習します。強制終了で `.run_XXXX.lock` が残った場合は、その run の親・子プロセスがすべて終了したことを確認してから、該当のロックディレクトリを退避します。例は以下のとおりです。

```powershell
$InterruptedId = $Formal + 4
$Lock = ".\runs\.run_$InterruptedId.lock"
if (Test-Path $Lock) { Move-Item $Lock "$Lock.interrupted-$(Get-Date -Format yyyyMMdd-HHmmss)" }
Invoke-ExperimentRun $InterruptedId $RunArgs
```

既定と従来の `--all-methods` は従来の実行モードで、正式比較には `--experiment p0` または `--experiment all` を使います。正式比較では `--comparison` と `--ranking` に相当する評価を常に実行します。ネイティブ Windows での実行と CUDA の動作確認は未実施です。WSL2 では CMake・Ninja・gnuplot を WSL2 側に用意し、`printf '%s\n' 9302 | ./build/experiment/project10_run --experiment all --reuse-existing --jobs 4 --png` のように実行できます。

## 集計済みの結果から手法を選んで描画

`project10_plot --experiment-summary` は、集計ディレクトリの `summary.csv` を manifest の SHA-256 と照合してから、指定した手法の条件付きMSEと正規化重み付きKendall距離を描画します。`--rainbow` では `--method` の指定順に虹の7色を割り当てます。図のタイトルに生成モデルを表示するには `--title-prefix` を指定します。出力先には新規ディレクトリを指定します。

```bash
./build/experiment/project10_plot --experiment-summary runs/experiments/run_9400 \
  --output build/selected-graphs --title-prefix 'Probit generation' --rainbow --png \
  --method Elo --method AdvantageElo --method Glicko2 --method rankedGlicko2 \
  --method TrueSkillSide --method NeuralSkillProbit --method Integrated-zero-start
```

## 検証結果

旧評価ブランチの対応差・t区間の計算と試合前ログの検証を取り込み、既存のMSE・Kendall評価器に接続しました。探索、Fisher scoring、初期分散調整に関する設定は固定履歴比較の対象外です。[旧評価ブランチ](https://github.com/Project-Programming-2026/Project10/tree/feat/integrated-evaluation-review)

Release の CTest 60件が通過しました。8人のS0・S1で、fixed・adaptive・zero-start の予測、試合前ログ、先手効果、周辺分布のCSVが個別CLIの出力とSHA-256で一致しました。両マッチング方式の生成と評価、T8の欠測の保存・読み込み・描画、描画失敗時の公開拒否、既存runの上書き拒否、改変された予測やモデルの再利用拒否を検査しました。

正式な尺度を記録し、ローカル環境で疎通試験と開発runを確認してから20履歴を実行してください。以前の結果と比較する場合は、先後ラベル・生成尺度・学習元・マッチング方式・評価指標を照合してください。
