#include "neuralskill_cuda.hpp"

#include "cuda_support.cuh"
#include "neuralskill_integration.hpp"

#include <algorithm>
#include <numeric>
#include <utility>

namespace project10::ratings::neural_detail {
namespace {

using cuda_detail::DeviceBuffer;
using cuda_detail::check;
constexpr int threadsPerBlock = 128;
constexpr int nodesPerIntegral = 8;
constexpr int threadsPerMatch = 2 * nodesPerIntegral;
constexpr int matchesPerBlock = threadsPerBlock / threadsPerMatch;

struct TrainingMatch {
  Match match;
  std::size_t originalIndex;
};

struct ParallelQuadrature {
  int lane;
  unsigned int mask;

  __host__ __device__ QuadratureValues operator()(const Density& density, double middle, double half) const {
#if defined(__CUDA_ARCH__)
    auto values = sampleNode(density, middle, half, lane);
    for (int j = 0; j < 3; ++j) {
      auto& fine = values.fine.values[j];
      auto& coarse = values.coarse.values[j];
      for (int peers = nodesPerIntegral / 2; peers > 0; peers /= 2) {
        fine += __shfl_down_sync(mask, fine, peers, nodesPerIntegral);
        coarse += __shfl_down_sync(mask, coarse, peers, nodesPerIntegral);
      }
      fine = __shfl_sync(mask, fine, 0, nodesPerIntegral);
      coarse = __shfl_sync(mask, coarse, 0, nodesPerIntegral);
    }
    return values;
#else
    return SerialQuadrature{}(density, middle, half);
#endif
  }

  __host__ __device__ bool less(const Density& density, double first, double second) const {
#if defined(__CUDA_ARCH__)
    double value = 0;
    if (lane < 2) value = density.logarithm(lane == 0 ? first : second);
    const double left = __shfl_sync(mask, value, 0, nodesPerIntegral);
    const double right = __shfl_sync(mask, value, 1, nodesPerIntegral);
    return left < right;
#else
    return SerialQuadrature{}.less(density, first, second);
#endif
  }
};

__global__ void replayWave(const TrainingMatch* batch, std::size_t count,
                           TrueSkillRating* players, NeuralSkillModel model, double* losses) {
  __shared__ double forecastLoss[matchesPerBlock];
  const int local = threadIdx.x / threadsPerMatch;
  const auto i = static_cast<std::size_t>(blockIdx.x) * matchesPerBlock + local;
  const ParallelQuadrature quadrature{static_cast<int>(threadIdx.x % nodesPerIntegral),
    0xffu << (threadIdx.x % 32 / nodesPerIntegral * nodesPerIntegral)};
  const bool update = threadIdx.x % threadsPerMatch >= nodesPerIntegral;
  TrueSkillRating nextA, nextB;
  bool success = false;
  if (i < count) {
    const auto& match = batch[i].match;
    nextA = players[match.playerA];
    nextB = players[match.playerB];
    const auto center = location(nextA.mu, nextB.mu, match.condition, model.side);
    const int sign = match.resultA == 1 ? 1 : -1;
    const double qa = nextA.sigma * nextA.sigma + tau * tau;
    const double qb = nextB.sigma * nextB.sigma + tau * tau;
    const double total = ::sqrt(qa + qb);
    const double width = (update ? total : ::hypot(nextA.sigma, nextB.sigma)) / matchNoise;
    Projection projection{};
    success = finite(center) && integrateNumerically(center, width, sign, model, 1.0, projection,
                                                     quadrature) == IntegralStatus::Success;
    if (update && success) posterior(nextA, nextB, qa, qb, total, projection);
    if (!update && quadrature.lane == 0)
      forecastLoss[local] = success ? -projection.logMass : ::nan("");
  }
  __syncthreads();  // 予測と更新の両方が旧レートの読み取りを終えてから保存する。
  if (i < count && update && quadrature.lane == 0) {
    const auto& [match, originalIndex] = batch[i];
    losses[originalIndex] = ::nan("");
    if (success && finite(forecastLoss[local]) && finite(nextA.mu) && finite(nextB.mu) &&
        nextA.sigma > 0 && nextB.sigma > 0 &&
        finite(nextA.sigma * nextA.sigma) && finite(nextB.sigma * nextB.sigma)) {
      players[match.playerA] = nextA;
      players[match.playerB] = nextB;
      losses[originalIndex] = forecastLoss[local];
    }
  }
}

}  // namespace

struct CudaLogisticLoss::State {
  std::vector<std::size_t> offsets;
  std::vector<TrueSkillRating> initialRatings;
  std::vector<double> losses;
  DeviceBuffer<TrainingMatch> matches;
  DeviceBuffer<TrueSkillRating> players;
  DeviceBuffer<double> deviceLosses;
};

CudaLogisticLoss::CudaLogisticLoss(int numPlayers, const std::vector<Match>& matches, bool requireWideWaves) {
  // 各選手にとって直前の試合より後ろのグループを割り当てる。
  // 同じグループの試合は選手を共有しないため、順番を変えずに依存関係を満たせる。
  std::vector<std::size_t> next(numPlayers), groups(matches.size()), counts;
  for (std::size_t i = 0; i < matches.size(); ++i) {
    const auto& match = matches[i];
    auto& a = next[match.playerA];
    auto& b = next[match.playerB];
    const auto group = std::max(a, b);
    a = b = group + 1;
    groups[i] = group;
    if (group == counts.size()) counts.push_back(0);
    ++counts[group];
  }
  if (requireWideWaves && matches.size() / counts.size() < 32) return;
  if (!cuda_detail::hasDevice()) return;
  cudaFuncAttributes attributes{};
  const auto kernelStatus = cudaFuncGetAttributes(&attributes, replayWave);
  if (cuda_detail::unsupported(kernelStatus)) return;
  check(kernelStatus);

  auto state = std::make_unique<State>();
  state->offsets.resize(counts.size() + 1);
  std::partial_sum(counts.begin(), counts.end(), state->offsets.begin() + 1);
  auto writeAt = state->offsets;
  std::vector<TrainingMatch> ordered(matches.size());
  for (std::size_t i = 0; i < matches.size(); ++i)
    ordered[writeAt[groups[i]]++] = {matches[i], i};

  // 適応積分は区間を分割するたびに再帰する。既存のスタック上限が高い場合は維持する。
  std::size_t stackSize = 0;
  check(cudaDeviceGetLimit(&stackSize, cudaLimitStackSize));
  if (stackSize < 8192) {
    const auto status = cudaDeviceSetLimit(cudaLimitStackSize, 8192);
    if (status == cudaErrorMemoryAllocation || cuda_detail::unsupported(status)) return;
    check(status);
  }
  if (!state->matches.allocate(matches.size()) || !state->players.allocate(numPlayers) ||
      !state->deviceLosses.allocate(matches.size())) return;
  check(cudaMemcpy(state->matches.data, ordered.data(), ordered.size() * sizeof(TrainingMatch),
                   cudaMemcpyHostToDevice));
  state->initialRatings.resize(numPlayers);
  state->losses.resize(matches.size());
  state_ = std::move(state);
}

CudaLogisticLoss::~CudaLogisticLoss() = default;

CudaLogisticLoss::operator bool() const { return state_ != nullptr; }

double CudaLogisticLoss::evaluate(const NeuralSkillModel& model) {
  auto& state = *state_;
  check(cudaMemcpy(state.players.data, state.initialRatings.data(),
                   state.initialRatings.size() * sizeof(TrueSkillRating), cudaMemcpyHostToDevice));
  for (std::size_t group = 1; group < state.offsets.size(); ++group) {
    const auto begin = state.offsets[group - 1];
    const auto count = state.offsets[group] - begin;
    const auto blocks = static_cast<unsigned int>((count + matchesPerBlock - 1) / matchesPerBlock);
    replayWave<<<blocks, threadsPerBlock>>>(state.matches.data + begin, count, state.players.data,
                                           model, state.deviceLosses.data);
    check(cudaGetLastError());
  }
  check(cudaMemcpy(state.losses.data(), state.deviceLosses.data, state.losses.size() * sizeof(double),
                   cudaMemcpyDeviceToHost));
  double total = 0.0;
  for (double value : state.losses) {
    if (!finite(value)) throw std::runtime_error("CUDAでのNeuralSkillの数値積分に失敗しました。");
    total += value;
  }
  return total / state.losses.size();
}

}  // namespace project10::ratings::neural_detail
