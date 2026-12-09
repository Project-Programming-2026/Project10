# マッチングの診断指標

`project10_matching_diagnostics` は、保存済みの `matches.csv` と `conditions.csv` を読み、評価間隔ごとにマッチングの偏りを表す5つの指標を `diagnostics.csv` に書き出します。仕様書9.6節の追加分析で、通常のスキルマッチングで異なる実力帯の対戦が減るかどうかを、マッチング方式の間で比べるために使います。

対戦履歴を読むだけで、生成・推定・評価の結果は変わりません。CMakeの任意ターゲットとして登録しており、`-DPROJECT10_ENABLE_MATCHING_DIAGNOSTICS=OFF` で外せます。

## 実行方法

`runs/` があるディレクトリで実行し、`Enter run ID:` に対象runのIDを入力します。

```sh
cmake --build build/dev --target project10_matching_diagnostics
./build/dev/project10_matching_diagnostics
```

入力は `runs/run_XXXX/` の次の3ファイルです。

| ファイル | 使う内容 |
| --- | --- |
| `config.json` | `num_players`、`matches_per_player`、`evaluation_interval_matches_per_player`、`rating_period_matches_per_player`。`files.players` と `files.matches` は規定の名前に限ります |
| `matches.csv` | 対戦の組と順序。勝敗は使いません |
| `conditions.csv` | 先後 `z`。`+1` は履歴のAが先手、`-1` はBが先手です |

`matches.csv` と `conditions.csv` は推定CLIと同じ読み込み関数で検証するので、試合IDの欠番、範囲外のID、自己対戦、条件の欠落や重複はエラーになります。さらに1ラウンド（`match_id` 順の `num_players / 2` 試合）の中で、全員がちょうど1試合ずつ行っていることも確かめます。`uniform_random` と `glicko2_skill` で生成した履歴はこの形です。

結果は `runs/run_XXXX/diagnostics.csv` に保存します。すでにある場合は上書きせずに止まります。エラーのときはファイルを作りません。

## 指標の定義

各行はそのラウンドまでの全試合を累積した値です。行は評価間隔の倍数のラウンドにだけ出力します。総ラウンド数が評価間隔の倍数でない場合、最後の倍数より後のラウンドは行に含めません。

| 列 | 定義 |
| --- | --- |
| `round` | 1人当たりの累積試合数 |
| `components` | 全選手を頂点、それまでの試合を辺とする対戦グラフの連結成分数。まだ誰とも対戦していない選手は1人で1成分と数えます。Union-Findで求めます |
| `max_component` | 最大の連結成分に含まれる人数 |
| `mean_unique_opponents` | 各選手がそれまでに対戦した異なる相手の人数の、全選手平均 |
| `repeat_rate` | 既出ペアの試合数 / 累積試合数。同じ2人が以前に対戦していた試合を既出ペアと数え、AとBの並び順は区別しません。各ペアの初戦は数えません |
| `mean_abs_side_imbalance` | 各選手の \|先手回数 − 後手回数\| の、全選手平均 |

例えば4人で (0,1) と (2,3) だけなら `components` は2、`max_component` は2です。ここに (1,2) が加わると、`components` は1、`max_component` は4になります。

正解勝率CSVからMSEの下限を求める処理（仕様書9.6節の任意項目）は含みません。
