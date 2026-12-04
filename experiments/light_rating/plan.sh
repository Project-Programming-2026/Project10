#!/bin/bash
# 軽い推定手法の段階的な実験の全runを出力する。
# 使い方：plan.sh 段階
#   histories：「history 履歴runID 試行 シードの基数」。試行ごとの対戦履歴を1つ作る
#   それ以外：「段階 runID 試行 シードの基数 初期RD 更新期間 rd_growth 手法...」
# 対戦の組み方はPR #41のスキルマッチ（Glicko-2のレート、期間10）で固定し、同じ試行の全runで同じ履歴を使う。
# 各段階では、前の段階で選んだ設定から推定方法の設定を1つだけ変える。値は調整用5試行で選び、評価用10試行で確かめる。
# 選んだ値が前の段階と同じなら、その段階の評価用は前の段階の評価用と同一になるため実行しない。
# シード：能力・組み合わせ・勝敗 = 基数+1・+2・+3。調整用は 2026112500+10×試行、評価用は 2026113000+10×試行
# （組み方と推定方法の対照実験と同じ）。
set -euo pipefail
tuning() { for t in $(seq 1 5); do echo "$1 $(($2 + t)) $t $((2026112500 + 10 * t))${3:+ $3}"; done; }
evaluation() { for t in $(seq 1 10); do echo "$1 $(($2 + t)) $t $((2026113000 + 10 * t))${3:+ $3}"; done; }
need() { [ -n "$1" ] || { echo "前の段階の値を先に選んでください" >&2; exit 1; }; }

# 調整の候補
GRID_RD="150 180 210 250 300 350 230 270"  # Glickoの初期RD（RDの上限も兼ねる）。最良の250の前後を細かく見るため、
                                          # 評価用を実行する前に230・270を追加した
GRID_PERIOD="1 2 5"                       # Glickoの更新期間（各人の試合数）。10は初期RDの調整で測る
GRID_GROWTH="5 10 15 20 30 50"            # Glickoのrd_growth（原典のc）。0は初期RDの調整で測る
# 調整用5試行で選んだ値（未選択なら空）
CHOSEN_RD=250
CHOSEN_PERIOD=10  # 変えない（10が最良）。評価用はrd_evaluationと同一
CHOSEN_GROWTH=5  # 0との差は0.05%で、ばらつきより小さい

# 全履歴推定の軽量化：各評価時点で収束まで繰り返す代わりに、前の時点の解からK回だけ更新する（--sweeps K）。
# 選び方：調整用5試行で、収束させた場合との平均MSEの差が+0.1%以内のうち最小のK。
GRID_SWEEPS="1 2 3 5"
CHOSEN_SWEEPS=3  # 差は+0.05%（2は+0.27%）

# 全履歴推定の段階2（固定ラグ）：直近L評価時点の試合だけを保持し、古い試合は各人の正規分布へ取り込む（--window L）。
# 更新回数は段階1で選んだKのまま。Lを指定しない場合（全試合を保持）はsweeps_tuningのWholeHistoryKで測った。
# 選び方：段階1と同じく、調整用5試行で、収束させた全履歴推定との平均MSEの差が+0.1%以内のうち最小のL。
GRID_WINDOW="1 2 3 5 10"
CHOSEN_WINDOW=10  # 差は+0.06%（5は+0.14%）

case ${1:-} in
  histories)
    tuning history 4000 ""; evaluation history 4010 "" ;;
  confirmation_histories)  # 組み合わせの比較の確認用。調整にも選択にも使っていない新しいシード 2026120200+10×試行
    for t in $(seq 1 10); do echo "history $((4020 + t)) $t $((2026120200 + 10 * t))"; done ;;
  reference)  # 基準：Glicko-2（段階0）、全履歴推定（重い参考）、Glicko（初期RD 350・期間10・c 0、段階1）
    evaluation reference 4100 "350 10 0 Glicko2 WholeHistory Glicko" ;;
  rd_tuning)  # 段階2：Glickoの初期RDを変える
    l=0; for rd in $GRID_RD; do l=$((l + 1)); tuning rd_tuning $((4200 + l * 10)) "$rd 10 0 Glicko"; done ;;
  rd_evaluation)
    need "$CHOSEN_RD"; evaluation rd_evaluation 4300 "$CHOSEN_RD 10 0 Glicko" ;;
  period_tuning)  # 段階3：Glickoの更新期間を変える
    need "$CHOSEN_RD"
    l=0; for p in $GRID_PERIOD; do
      l=$((l + 1)); tuning period_tuning $((4400 + l * 10)) "$CHOSEN_RD $p 0 Glicko"
    done ;;
  growth_tuning)  # 段階4：Glickoのrd_growthを変える
    need "$CHOSEN_PERIOD"
    l=0; for c in $GRID_GROWTH; do
      l=$((l + 1)); tuning growth_tuning $((4600 + l * 10)) "$CHOSEN_RD $CHOSEN_PERIOD $c Glicko"
    done ;;
  growth_evaluation)
    need "$CHOSEN_GROWTH"; evaluation growth_evaluation 4700 "$CHOSEN_RD $CHOSEN_PERIOD $CHOSEN_GROWTH Glicko" ;;
  sweeps_tuning)  # 全履歴推定の段階1：各評価時点の更新回数を変える（収束まで＝現行も同じrunで測る）
    tuning sweeps_tuning 4800 "350 10 0 WholeHistory$(for k in $GRID_SWEEPS; do printf " WholeHistory%s" "$k"; done)" ;;
  sweeps_evaluation)
    need "$CHOSEN_SWEEPS"; evaluation sweeps_evaluation 4900 "350 10 0 WholeHistory$CHOSEN_SWEEPS" ;;
  window_tuning)  # 全履歴推定の段階2：保持する評価時点の数を変える
    need "$CHOSEN_SWEEPS"
    tuning window_tuning 5000 "350 10 0$(for l in $GRID_WINDOW; do printf " WholeHistory%sW%s" "$CHOSEN_SWEEPS" "$l"; done)" ;;
  window_evaluation)
    need "$CHOSEN_WINDOW"; evaluation window_evaluation 5100 "350 10 0 WholeHistory${CHOSEN_SWEEPS}W$CHOSEN_WINDOW" ;;
  parallel_glicko)  # 並列の比較：Glicko（初期RD 350・期間10・c 0、referenceにある）から1か所だけ変える。
    # 初期RDだけ250にした版はrd_evaluationにある。期間は調整用で10以外では5が最良だったので5を使う。
    evaluation parallel_glicko 5200 "350 5 0 Glicko"; evaluation parallel_glicko 5300 "350 10 5 Glicko" ;;
  *) echo "usage: plan.sh histories|confirmation_histories|reference|rd_tuning|rd_evaluation|period_tuning|growth_tuning|growth_evaluation|sweeps_tuning|sweeps_evaluation|window_tuning|window_evaluation|parallel_glicko" >&2
     exit 1 ;;
esac
