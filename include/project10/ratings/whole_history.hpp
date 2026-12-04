#pragma once

// 全履歴推定：評価時点ごとに、それまでに観測した全試合から全員のレートを推定し直す。
// 能力が変化しないBradley–Terryモデル（Glicko-2尺度のロジスティック）と、全員に共通の
// 正規分布の事前分布による事後最頻値を求め、RDは1人ずつのヘッセ行列から近似する。
// 出典：Coulom「Whole-History Rating」（https://www.remi-coulom.fr/WHR/WHR.pdf、2008年版）の
// 全履歴の事後最頻値とヘッセ行列による不確実性。原典との違い（時間変化なし、正規分布の事前分布、
// Glickoの予測式）はdocs/references.mdに記録する。入力はプレイヤーIDと勝敗のみ。

#include "project10/simulation/matches.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace project10::ratings {

// ratingとratingDeviationはGlicko（初代）と同じレート尺度（未評価は1500）。
// ratingDeviationは推定の不確実性で、生成器のperformance_stdとは別物。
struct WholeHistoryEstimate {
  double rating;
  double ratingDeviation;
};

// 観測した試合を保持し、refit()またはrefitWithSweeps()で推定し直す。前回の推定値から計算を始める。
// 保持している試合は、相手ごとに「対戦数と勝数」へまとめる。能力が変化しないモデルでは、同じ2人の試合は
// どれもレート差だけで決まるので、まとめても対数尤度・勾配・ヘッセ行列は変わらない。1回の更新の計算量は、
// 各人の試合数ではなく、対戦した相手の数（人数−1以下）に比例する。
class WholeHistoryEstimator {
public:
  // priorRatingDeviationは全員に共通の事前分布N(1500, priorRatingDeviation²)の標準偏差（レート尺度）。
  // keptBatchesを指定すると固定ラグの近似になる：addMatches()の1回分を1つのまとまりとし、直近keptBatches個の
  // まとまりの試合だけを保持する。推定し直すたびに、それより古いまとまりを、その時点の推定値（相手も含む）の
  // 周りの2次近似で各人の正規分布（事前分布に畳み込んだもの）へ取り込み、試合は捨てる。
  // std::nulloptなら全試合を保持する（全履歴推定）。keptBatchesは1以上。
  WholeHistoryEstimator(int numPlayers, double priorRatingDeviation,
                        std::optional<int> keptBatches = std::nullopt);

  // 試合を1つのまとまりとして追加する。プレイヤーID・自己対戦・勝敗を検証し、不正なら何も追加しない。
  void addMatches(const std::vector<Match>& matches);

  // 追加済みの全試合で事後最頻値とRDを求め直す。収束しない場合や非有限値は例外にする。
  const std::vector<WholeHistoryEstimate>& refit();

  // refit()の軽い近似。前回の解から始め、全員の更新（1人ずつのニュートン更新を全員に1回）を
  // sweeps回だけ行い、その点でRDを求める。収束は確かめない。sweepsは1以上。非有限値は例外にする。
  const std::vector<WholeHistoryEstimate>& refitWithSweeps(int sweeps);

private:
  // 同じ相手との、保持している試合をまとめた記録。勝敗は0か1なので、整数で正確に足し引きできる。
  struct Record {
    int opponent;
    int games;  // 対戦数
    int wins;   // そのうち自分が勝った数
  };
  // 固定ラグで、古いまとまりを取り込むために1試合ずつ持つ記録。
  struct Game {
    int opponent;
    int score;           // 自分の勝ち1・負け0
    std::size_t batch;   // 追加したまとまりの番号（0から）
  };
  void addResult(int player, int opponent, int score);  // 1試合の結果を自分の記録へ加える
  double sweep();  // 全員を1回ずつ更新し、更新幅の最大値（Glicko-2尺度）を返す
  const std::vector<WholeHistoryEstimate>& updateEstimates();  // 現在の解でRDを求め、レート尺度へ戻す
  void absorbOldBatches();  // 保持数を超えた古いまとまりを各人の正規分布へ取り込み、試合を捨てる
  std::optional<int> keptBatches_;
  std::size_t addedBatches_ = 0;     // addMatches()で追加したまとまりの数
  std::size_t absorbedBatches_ = 0;  // 取り込んで捨てたまとまりの数
  // 各人の正規分布（Glicko-2尺度の平均と精度）。初めは事前分布N(0, φ0²)で、取り込むたびに更新する。
  std::vector<double> anchorMeans_;
  std::vector<double> anchorPrecisions_;
  std::vector<std::vector<Record>> records_;  // 相手ごとの記録（各人、初めて対戦した順）
  std::vector<std::unordered_map<int, std::size_t>> recordIndex_;  // 相手のID → records_[自分]の添字
  std::vector<std::vector<Game>> games_;  // 固定ラグだけで使う、まだ取り込んでいない試合（各人、追加した順）
  std::vector<double> scaledRatings_;  // Glicko-2尺度の推定値（前回の解）
  std::vector<WholeHistoryEstimate> estimates_;
};

// AがBに勝つ予測確率。Glicko（初代）の予測式に両者のRDを渡す。
double calculateWholeHistoryWinProbability(
  const WholeHistoryEstimate& playerA,
  const WholeHistoryEstimate& playerB
);

using WholeHistoryPredictionConsumer =
  std::function<void(int matchesPerPlayer, int playerA, int playerB, double probabilityAWins)>;

// 評価時点ごとの推定し直し方。既定値は全試合を保持し、収束するまで推定する（全履歴推定）。
struct WholeHistoryCheckpointOptions {
  // 値があれば、各時点で前の時点の解からその回数だけ全員を更新する（refitWithSweeps）。なければ収束まで（refit）。
  std::optional<int> sweepsPerCheckpoint;
  // 値があれば、直近その数の評価時点の間の試合だけを保持する（固定ラグの近似、WholeHistoryEstimatorのkeptBatches）。
  std::optional<int> keptCheckpoints;
};

// 試合順の対戦履歴を先頭から追加し、全員の累積対戦数がintervalの倍数で揃った時点ごとに
// 推定し直して、全a < bの予測勝率をconsumeへ渡す。期間（periodID）は使わない。
// 試合は評価時点の間ごとに1つのまとまりとして追加し、推定し直し方はoptionsに従う。
// 評価時点で対戦数が揃わない場合と、最後に全員の対戦数が揃わない場合は拒否する。
void predictWholeHistoryAtCheckpoints(
  int numPlayers,
  int interval,
  const std::vector<Match>& matches,
  double priorRatingDeviation,
  const WholeHistoryCheckpointOptions& options,
  const WholeHistoryPredictionConsumer& consume
);

}  // namespace project10::ratings
