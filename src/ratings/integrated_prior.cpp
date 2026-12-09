#include "project10/ratings/integrated_prior.hpp"

#include <cmath>
#include <stdexcept>

namespace project10::ratings {
namespace {

bool isAllowedAlpha(double alpha) {
  return alpha == 0.0 || alpha == 0.25 || alpha == 0.5;
}

long double secondMoment(const std::vector<Marginal>& trainingMarginals) {
  if (trainingMarginals.empty()) {
    throw std::invalid_argument("学習runの平均・分散一覧が空です。");
  }
  long double sum = 0.0L;
  for (const auto& marginal : trainingMarginals) {
    if (!std::isfinite(marginal.mean) ||
        !std::isfinite(marginal.variance) ||
        marginal.variance < 0.0) {
      throw std::invalid_argument("学習runの平均または分散が不正です。");
    }
    const long double mean = static_cast<long double>(marginal.mean);
    sum += mean * mean + static_cast<long double>(marginal.variance);
  }
  return sum / static_cast<long double>(trainingMarginals.size());
}

}  // namespace

double estimateInitialVariance(
    const std::vector<Marginal>& trainingMarginals,
    double alpha)
{
    if (trainingMarginals.empty()) {
        throw std::invalid_argument("学習runの平均・分散一覧が空です。");
    }
    if (!isAllowedAlpha(alpha)) {
        throw std::invalid_argument("alphaは0、0.25、0.5のいずれかにしてください。");
    }

    const long double T = secondMoment(trainingMarginals);

    // alpha=0では学習分布に依存せず、標準の初期分散2を用いる。
    if (alpha == 0.0) return 2.0;

    const long double initialVariance =
        (1.0L - static_cast<long double>(alpha)) * 2.0L +
        static_cast<long double>(alpha) * T;

    // 仕様書4.3節に従い、初期個人分散を[1, 4]に制限する。
    if (initialVariance < 1.0L) return 1.0;
    if (initialVariance > 4.0L) return 4.0;
    return static_cast<double>(initialVariance);
}

double referenceSecondMoment(const std::vector<Marginal>& trainingMarginals) {
  return static_cast<double>(secondMoment(trainingMarginals));
}

double chooseAlpha(const std::vector<AlphaCandidate>& candidates) {
  bool seen[3] = {false, false, false};
  for (const auto& candidate : candidates) {
    if (!isAllowedAlpha(candidate.alpha)) {
      throw std::invalid_argument("alphaは0、0.25、0.5のいずれかにしてください。");
    }
    const auto index = static_cast<int>(candidate.alpha * 4.0);
    if (seen[index]) throw std::invalid_argument("同じalphaの候補が重複しています。");
    seen[index] = true;
    if (!std::isfinite(candidate.development_log_loss) || candidate.development_log_loss < 0.0) {
      throw std::invalid_argument("開発用のLog Lossは0以上の有限値で指定してください。");
    }
  }
  if (candidates.size() != 3) {
    throw std::invalid_argument("alpha=0、0.25、0.5の候補をすべて評価してください。");
  }

  const AlphaCandidate* best = &candidates.front();
  for (const auto& candidate : candidates) {
    if (candidate.development_log_loss < best->development_log_loss ||
        (candidate.development_log_loss == best->development_log_loss && candidate.alpha < best->alpha)) {
      best = &candidate;
    }
  }
  return best->alpha;
}

} // namespace project10::ratings
