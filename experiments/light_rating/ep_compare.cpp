// 文献の手法との組み合わせを比べる探索用プログラム（本体のコードには入れていない）。
// TrueSkill Through Time（Landfried & Mocskos 2025、Journal of Statistical Software 112(6)、
// doi:10.18637/jss.v112.i06。元はDangauthier, Herbrich, Minka & Graepel 2007、NIPS 20）の考え方を、
// 能力が変化しない（γ=0）2人対戦・引き分けなしに当てはめ、今の全履歴推定と1か所ずつ変えて比べる。
//
//   LogitMAP   今の全履歴推定（ロジスティックのBradley–Terry、事後最頻値、project10の実装をそのまま使う）
//   ProbitMAP  モデルだけTrueSkillの形（出来 p ~ N(s, β²)、勝率 Φ((sa − sb)/√(2β²))）に変え、推論は事後最頻値
//   ProbitEP   同じモデルで、推論を期待値伝播（EP）に変える（TrueSkill Through Timeのγ=0の場合）
//   LogitEP    モデルは今のロジスティックのまま、推論だけEPに変える
//   Glicko     比較の基準。project10のGlicko（初代）の関数をそのまま使い、評価時点の間（各人10試合）を1期間として更新する
// どれも、評価時点（各人10試合）ごとに前の時点の状態からsweeps回だけ更新する（sweepsが0なら収束まで）。
// 直近window時点の試合だけを更新する（windowが0なら全試合）。windowより古い試合は、最頻値では各人の正規分布へ畳み込み、EPでは尤度メッセージを
// 固定する（事後分布に残したまま更新しない）。
//
// EPの1試合の更新：その試合のメッセージを除いた分布（within prior）N(μa, va)・N(μb, vb)から、勝者a・敗者bの
// 差 d の分布 N(m, s²)を作り、尤度を掛けた分布の平均と分散に合わせた正規分布へ置き換える（モーメント一致）。
//   ProbitEP：s² = va + vb + 2β²、t = m/s、v = φ(t)/Φ(t)、w = v(v + t)
//             μa' = μa + va/s·v、va' = va(1 − va/s²·w)（敗者は符号を逆に）。TrueSkillの2人の式と同じ。
//   LogitEP ：s² = va + vb、尤度 σ(d)。εの平均 E[ε]・分散 V[ε]（d = m + sε、εは標準正規分布を σ(d)で傾けたもの）を
//             台形則（ε∈[−5, 5]、刻み1.0の11点）で求め、μa' = μa + va/s·E[ε]、va' = va − va²/s²·(1 − V[ε])。
// 新しい尤度メッセージ = 更新後の分布 ÷ within prior（自然パラメータの差）。
// 予測：ProbitMAP・ProbitEPは Φ((μa − μb)/√(2β² + σa² + σb²))、LogitMAP・LogitEPはGlickoの予測式（今と同じ）。
// 事前分布の幅は真の値を使わずに選ぶ：各評価時点の推定で次の時点の試合を予測した対数尤度（evidence）を出す。
// 真の値（潜在能力）はMSEの計算にだけ使う。
//
// 使い方：ep_compare runディレクトリ [--matches 対戦履歴CSV] [--curve] 指定...
//   --matchesを付けると、runのmatches.csvの代わりにその履歴を使う（設定・潜在能力はrunのものを使う）。
//   --curveを付けると、評価時点ごとのMSEと推定の計算秒も「curve,手法,window,幅,sweeps,各人の試合数,MSE,秒」の行で出す。
//   指定は「手法:window:事前分布の幅[:sweeps]」。手法はLogitMAP・ProbitMAP・ProbitEP・LogitEP。sweepsの既定は3、0は収束まで
//   （LogitMAPはproject10のrefit()、ProbitMAPは更新幅の最大が1e-10以下、EPは平均の変化の最大が1e-9以下で止める）。
//   幅はLogitMAP・LogitEPではレート尺度のRD（例：210）、ProbitMAP・ProbitEPではβ=1に対するσ0（例：1.0）。
//   Glickoだけは「Glicko:初期RD:rd_growth」と書く（例：Glicko:350:0）。出力のwindowとsweepsの欄は0にする。
// 出力（1行1指定）：手法,window,幅,sweeps,20時点の平均MSE,次の時点の予測の平均対数尤度,推定の計算秒
#include "project10/io/config.hpp"
#include "project10/io/csv.hpp"
#include "project10/ratings/glicko.hpp"
#include "project10/ratings/whole_history.hpp"
#include "project10/simulation/win_probability.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace pr = project10::ratings;

namespace {

constexpr double scaleFactor = 173.7178;  // レート尺度とGlicko-2尺度の比
constexpr int maxSweeps = 100000;  // 収束までのときの上限。超えたら収束失敗とする
constexpr double beta = 1.0;  // ProbitMAP・ProbitEPの出来の標準偏差（σ0との比だけが効く）
const double pi = std::acos(-1.0);

double normalCdf(double x) { return 0.5 * std::erfc(-x / std::sqrt(2.0)); }
double normalPdf(double x) { return std::exp(-0.5 * x * x) / std::sqrt(2.0 * pi); }
// v = φ(t)/Φ(t)。Φ(t)が0に丸められる極端な負のtでは、漸近形 −t を使う。
double vFunction(double t) {
  const double cdf = normalCdf(t);
  return cdf > 1e-300 ? normalPdf(t) / cdf : -t;
}
double wFunction(double t) {
  const double v = vFunction(t);
  return v * (v + t);
}

struct Game {
  int winner;
  int loser;
};

// 試合をまとまり（評価時点の間）ごとに持ち、直近windowまとまりの範囲を返す。
struct Batches {
  std::vector<Game> games;
  std::vector<std::size_t> starts;
  int window = 0;
  void add(const std::vector<Game>& batch) {
    starts.push_back(games.size());
    games.insert(games.end(), batch.begin(), batch.end());
  }
  // 更新の対象：直近window+1まとまり（今回追加した分を含む）。windowが0なら全部。
  std::size_t firstActive() const {
    if (window <= 0 || static_cast<int>(starts.size()) <= window + 1) return 0;
    return starts[starts.size() - static_cast<std::size_t>(window) - 1];
  }
};

// ---- 今の全履歴推定（project10の実装）----
struct LogitMAP {
  pr::WholeHistoryEstimator estimator;
  std::vector<pr::WholeHistoryEstimate> estimates;
  int sweeps;
  LogitMAP(int n, double rd, int window, int sweepCount)
    : estimator(n, rd, window > 0 ? std::optional<int>(window) : std::nullopt), estimates(n, {1500.0, rd}),
      sweeps(sweepCount) {}
  void add(const std::vector<Game>& batch) {
    std::vector<Match> matches;
    for (const Game& g : batch) matches.push_back({0, 0, g.winner, g.loser, 1});
    estimator.addMatches(matches);
  }
  void update() { estimates = sweeps == 0 ? estimator.refit() : estimator.refitWithSweeps(sweeps); }
  double probability(int a, int b) const {
    return pr::calculateWholeHistoryWinProbability(estimates[a], estimates[b]);
  }
};

// ---- 出来が正規分布のモデルの事後最頻値（Gauss–Seidelのニュートン更新）----
// 古いまとまりは、今の推定値の周りの2次近似で各人の正規分布へ畳み込む（LogitMAPと同じ扱い）。
struct ProbitMAP {
  Batches batches;
  std::vector<double> x, anchorMean, anchorPrecision, variance;
  std::size_t absorbedUntil = 0;
  int sweeps;
  ProbitMAP(int n, double sigma0, int window, int sweepCount)
    : x(n, 0.0), anchorMean(n, 0.0), anchorPrecision(n, 1.0 / (sigma0 * sigma0)), variance(n, sigma0 * sigma0),
      sweeps(sweepCount) {
    batches.window = window;
  }
  void add(const std::vector<Game>& batch) { batches.add(batch); }
  // 対戦1件の勾配と曲率（負の2階微分）を足す。sign=+1なら自分の勝ち。
  static void addTerm(double diff, double sign, double& gradient, double& information) {
    const double scale = std::sqrt(2.0) * beta;
    const double z = sign * diff / scale;
    gradient += sign * vFunction(z) / scale;
    information += wFunction(z) / (scale * scale);
  }
  void update() {
    const std::size_t first = batches.firstActive();
    // 更新の対象外になったまとまりを、今の推定値の周りで畳み込む
    for (std::size_t k = absorbedUntil; k < first; k++) {
      const Game& g = batches.games[k];
      for (const auto& [self, other, sign] : {std::tuple{g.winner, g.loser, 1.0}, std::tuple{g.loser, g.winner, -1.0}}) {
        double gradient = 0.0, information = 0.0;
        addTerm(x[self] - x[other], sign, gradient, information);
        const double precision = anchorPrecision[self] + information;
        anchorMean[self] = (anchorPrecision[self] * anchorMean[self] + information * x[self] + gradient) / precision;
        anchorPrecision[self] = precision;
      }
    }
    absorbedUntil = std::max(absorbedUntil, first);
    std::vector<std::vector<std::pair<int, double>>> adjacency(x.size());
    for (std::size_t k = first; k < batches.games.size(); k++) {
      adjacency[batches.games[k].winner].push_back({batches.games[k].loser, 1.0});
      adjacency[batches.games[k].loser].push_back({batches.games[k].winner, -1.0});
    }
    for (int sweep = 0;; sweep++) {
      if (sweep == maxSweeps) throw std::runtime_error("ProbitMAP did not converge");
      if (sweeps > 0 && sweep == sweeps) break;
      double largest = 0.0;
      for (std::size_t i = 0; i < x.size(); i++) {
        double gradient = -(x[i] - anchorMean[i]) * anchorPrecision[i];
        double information = anchorPrecision[i];
        for (const auto& [j, sign] : adjacency[i]) addTerm(x[i] - x[j], sign, gradient, information);
        x[i] += gradient / information;
        largest = std::max(largest, std::abs(gradient / information));
      }
      if (sweeps == 0 && largest <= 1e-10) break;
    }
    for (std::size_t i = 0; i < x.size(); i++) {
      double gradient = 0.0, information = anchorPrecision[i];
      for (const auto& [j, sign] : adjacency[i]) addTerm(x[i] - x[j], sign, gradient, information);
      variance[i] = 1.0 / information;
    }
  }
  double probability(int a, int b) const {
    return normalCdf((x[a] - x[b]) / std::sqrt(2 * beta * beta + variance[a] + variance[b]));
  }
};

// ---- 期待値伝播（ProbitEP・LogitEP共通の骨組み）----
struct EP {
  bool logistic;
  Batches batches;
  std::vector<double> messagePrecisionW, messageShiftW, messagePrecisionL, messageShiftL;  // 試合ごとの尤度メッセージ
  std::vector<double> precision, shift;  // 各人の事後分布（精度、精度×平均）
  std::vector<double> nodes, weights;    // LogitEPの台形則
  int sweeps;
  EP(int n, double priorPrecision, int window, bool isLogistic, int sweepCount)
    : logistic(isLogistic), precision(n, priorPrecision), shift(n, 0.0), sweeps(sweepCount) {
    batches.window = window;
    for (int k = -5; k <= 5; k++) {
      nodes.push_back(k);
      weights.push_back(normalPdf(k));  // 刻み1.0
    }
  }
  void add(const std::vector<Game>& batch) {
    batches.add(batch);
    messagePrecisionW.resize(batches.games.size(), 0.0);
    messageShiftW.resize(batches.games.size(), 0.0);
    messagePrecisionL.resize(batches.games.size(), 0.0);
    messageShiftL.resize(batches.games.size(), 0.0);
  }
  // 1試合を更新し、2人の平均の変化の大きいほうを返す
  double updateGame(std::size_t k) {
    const int a = batches.games[k].winner, b = batches.games[k].loser;
    const double precisionA = precision[a] - messagePrecisionW[k], shiftA = shift[a] - messageShiftW[k];
    const double precisionB = precision[b] - messagePrecisionL[k], shiftB = shift[b] - messageShiftL[k];
    const double meanA = shiftA / precisionA, varA = 1.0 / precisionA;
    const double meanB = shiftB / precisionB, varB = 1.0 / precisionB;
    double newMeanA, newVarA, newMeanB, newVarB;
    if (logistic) {
      const double m = meanA - meanB, s2 = varA + varB, s = std::sqrt(s2);
      double z0 = 0.0, z1 = 0.0, z2 = 0.0;
      for (std::size_t i = 0; i < nodes.size(); i++) {
        const double f = weights[i] / (1.0 + std::exp(-(m + s * nodes[i])));
        z0 += f;
        z1 += f * nodes[i];
        z2 += f * nodes[i] * nodes[i];
      }
      const double meanE = z1 / z0, varE = z2 / z0 - meanE * meanE;
      newMeanA = meanA + varA / s * meanE;
      newVarA = varA - varA * varA / s2 * (1.0 - varE);
      newMeanB = meanB - varB / s * meanE;
      newVarB = varB - varB * varB / s2 * (1.0 - varE);
    } else {
      const double c2 = 2 * beta * beta + varA + varB, c = std::sqrt(c2);
      const double t = (meanA - meanB) / c, v = vFunction(t), w = wFunction(t);
      newMeanA = meanA + varA / c * v;
      newVarA = varA * (1.0 - varA / c2 * w);
      newMeanB = meanB - varB / c * v;
      newVarB = varB * (1.0 - varB / c2 * w);
    }
    messagePrecisionW[k] = 1.0 / newVarA - precisionA;
    messageShiftW[k] = newMeanA / newVarA - shiftA;
    messagePrecisionL[k] = 1.0 / newVarB - precisionB;
    messageShiftL[k] = newMeanB / newVarB - shiftB;
    const double change = std::max(std::abs(newMeanA - shift[a] / precision[a]), std::abs(newMeanB - shift[b] / precision[b]));
    precision[a] = 1.0 / newVarA;
    shift[a] = newMeanA / newVarA;
    precision[b] = 1.0 / newVarB;
    shift[b] = newMeanB / newVarB;
    return change;
  }
  void update() {
    // 対象外になったまとまりのメッセージは事後分布に残したまま、もう更新しない
    const std::size_t first = batches.firstActive();
    for (int sweep = 0;; sweep++) {
      if (sweep == maxSweeps) throw std::runtime_error("EP did not converge");
      if (sweeps > 0 && sweep == sweeps) break;
      double largest = 0.0;
      for (std::size_t k = first; k < batches.games.size(); k++) largest = std::max(largest, updateGame(k));
      if (sweeps == 0 && largest <= 1e-9) break;
    }
  }
  double mean(int i) const { return shift[i] / precision[i]; }
  double variance(int i) const { return 1.0 / precision[i]; }
  double probability(int a, int b) const {
    if (logistic) {
      return pr::calculateWholeHistoryWinProbability({1500 + scaleFactor * mean(a), scaleFactor * std::sqrt(variance(a))},
                                                     {1500 + scaleFactor * mean(b), scaleFactor * std::sqrt(variance(b))});
    }
    return normalCdf((mean(a) - mean(b)) / std::sqrt(2 * beta * beta + variance(a) + variance(b)));
  }
};

// ---- 比較の基準：Glicko（初代）。正式なproject10_glickoと同じ関数で、まとまりごとに1期間として更新する ----
struct GlickoModel {
  double initialRD, rdGrowth;
  std::vector<GlickoState> states;
  std::vector<Match> pending;
  GlickoModel(int n, double rd, double growth)
    : initialRD(rd), rdGrowth(growth), states(initializeGlickoStates(n, 1500.0, rd)) {}
  void add(const std::vector<Game>& batch) {
    pending.clear();
    for (const Game& g : batch) {
      pending.push_back({static_cast<std::uint64_t>(pending.size()), 0, g.winner, g.loser, 1});
    }
  }
  void update() { states = updateGlickoPeriod(states, pending, initialRD, rdGrowth); }
  double probability(int a, int b) const { return calculateGlickoWinProbability(states[a], states[b]); }
};

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc < 3) throw std::invalid_argument("usage: ep_compare RUN_DIR [--matches FILE] METHOD:WINDOW:WIDTH...");
    const fs::path dir = argv[1];
    int firstSpec = 2;
    fs::path matchesFile = dir / "matches.csv";
    if (std::string(argv[2]) == "--matches") {
      if (argc < 5) throw std::invalid_argument("--matches needs a file and at least one spec");
      matchesFile = argv[3];
      firstSpec = 4;
    }
    bool curve = false;
    if (firstSpec < argc && std::string(argv[firstSpec]) == "--curve") {
      curve = true;
      firstSpec++;
    }
    const auto config = project10::io::loadSimulationConfigFile(dir / "config.json");
    const int n = config.numPlayers;
    const auto theta = project10::io::readLatentParametersCsv((dir / "latent_parameters.csv").string(), n);
    const auto matches = project10::io::readMatchesCsv(matchesFile.string(), n, config.matchesPerPlayer,
                                                       config.ratingPeriodMatchesPerPlayer);
    std::vector<double> truth;
    for (int a = 0; a < n; a++)
      for (int b = a + 1; b < n; b++) truth.push_back(project10::simulation::winProbability(theta[a], theta[b], config.winModel));
    constexpr int interval = 10;
    const std::size_t perCheckpoint = static_cast<std::size_t>(interval) * n / 2;
    std::vector<std::vector<Game>> batches;
    for (std::size_t s = 0; s < matches.size(); s += perCheckpoint) {
      std::vector<Game> batch;
      for (std::size_t k = s; k < s + perCheckpoint; k++) {
        const Match& m = matches[k];
        batch.push_back(m.resultA == 1 ? Game{m.playerA, m.playerB} : Game{m.playerB, m.playerA});
      }
      batches.push_back(batch);
    }
    const auto evaluate = [&](const std::string& name, int window, double width, int sweeps, auto& model) {
      double mseSum = 0.0, logLikelihood = 0.0, seconds = 0.0;
      long predicted = 0;
      for (std::size_t c = 0; c < batches.size(); c++) {
        // 次の時点の試合を、この時点までの推定で予測した対数尤度（真の値は使わない）
        if (c > 0) {
          for (const Game& g : batches[c]) {
            logLikelihood += std::log(model.probability(g.winner, g.loser));
            predicted++;
          }
        }
        const auto start = std::chrono::steady_clock::now();
        model.add(batches[c]);
        model.update();
        const double checkpointSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        seconds += checkpointSeconds;
        double sse = 0.0;
        std::size_t index = 0;
        for (int a = 0; a < n; a++)
          for (int b = a + 1; b < n; b++, index++) {
            const double p = model.probability(a, b);
            sse += (p - truth[index]) * (p - truth[index]);
          }
        mseSum += sse / static_cast<double>(truth.size());
        if (curve) {
          std::printf("curve,%s,%d,%g,%d,%zu,%.10f,%.6f\n", name.c_str(), window, width, sweeps, (c + 1) * interval,
                      sse / static_cast<double>(truth.size()), checkpointSeconds);
        }
      }
      std::printf("%s,%d,%g,%d,%.10f,%.8f,%.4f\n", name.c_str(), window, width, sweeps, mseSum / batches.size(),
                  logLikelihood / predicted, seconds);
    };
    for (int k = firstSpec; k < argc; k++) {
      if (std::string(argv[k]).rfind("Glicko:", 0) == 0) {
        std::stringstream spec(argv[k] + 7);
        std::string rdText, growthText;
        if (!std::getline(spec, rdText, ':') || !std::getline(spec, growthText)) {
          throw std::invalid_argument("bad spec: " + std::string(argv[k]));
        }
        GlickoModel model(n, std::stod(rdText), std::stod(growthText));
        evaluate("Glicko(c=" + growthText + ")", 0, std::stod(rdText), 0, model);
        continue;
      }
      std::stringstream spec(argv[k]);
      std::string name, windowText, widthText, sweepsText = "3";
      if (!std::getline(spec, name, ':') || !std::getline(spec, windowText, ':') || !std::getline(spec, widthText, ':')) {
        throw std::invalid_argument("bad spec: " + std::string(argv[k]));
      }
      std::getline(spec, sweepsText);
      const int window = std::stoi(windowText);
      const double width = std::stod(widthText);
      const int sweeps = std::stoi(sweepsText);
      if (window < 0 || sweeps < 0) throw std::invalid_argument("bad spec: " + std::string(argv[k]));
      if (name == "LogitMAP") {
        LogitMAP model(n, width, window, sweeps);
        evaluate(name, window, width, sweeps, model);
      } else if (name == "ProbitMAP") {
        ProbitMAP model(n, width, window, sweeps);
        evaluate(name, window, width, sweeps, model);
      } else if (name == "ProbitEP" || name == "LogitEP") {
        const bool logistic = name == "LogitEP";
        const double priorPrecision = logistic ? std::pow(scaleFactor / width, 2) : 1.0 / (width * width);
        EP model(n, priorPrecision, window, logistic, sweeps);
        evaluate(name, window, width, sweeps, model);
      } else {
        throw std::invalid_argument("unknown method: " + name);
      }
    }
  } catch (const std::exception& error) {
    std::fprintf(stderr, "error: %s\n", error.what());
    return 1;
  }
  return 0;
}
