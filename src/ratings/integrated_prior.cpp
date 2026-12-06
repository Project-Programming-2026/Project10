#include "project10/ratings/integrated_prior.hpp"

#include <cmath>
#include <stdexcept>

namespace project10::ratings {

double estimateInitialVariance(
    const std::vector<Marginal>& trainingMarginals,
    double alpha)
{
    if (trainingMarginals.empty()) {
        throw std::invalid_argument("学習runの平均・分散一覧が空です。");
    }
    if (!(alpha == 0.0 || alpha == 0.25 || alpha == 0.5)) {
        throw std::invalid_argument("alphaは0、0.25、0.5のいずれかにしてください。");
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

    // alpha=0では学習分布に依存せず、標準の初期分散2を用いる。
    if (alpha == 0.0) return 2.0;

    const long double T = sum / static_cast<long double>(trainingMarginals.size());
    const long double initialVariance =
        (1.0L - static_cast<long double>(alpha)) * 2.0L +
        static_cast<long double>(alpha) * T;

    // 仕様書4.3節に従い、初期個人分散を[1, 4]に制限する。
    if (initialVariance < 1.0L) return 1.0;
    if (initialVariance > 4.0L) return 4.0;
    return static_cast<double>(initialVariance);
}

} // namespace project10::ratings
