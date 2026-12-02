#include "ranknet_training.hpp"

#include "cuda_support.cuh"
#include <cooperative_groups.h>

#include <numeric>

namespace project10::ratings::ranknet {
namespace {

constexpr int blockSize = 32;
constexpr int blockCount = batchSize / blockSize;

using cuda_detail::DeviceBuffer;
using cuda_detail::check;
using cuda_detail::unsupported;

// グリッドを同期し、各ミニバッチが直前の重み更新を観測する。
__global__ void trainEpoch(const Example* train, const std::size_t* indices, std::size_t size,
                           OptimizerState* state, double* partials, int epoch) {
  __shared__ double gradients[blockSize][weightCount];
  const auto grid = cooperative_groups::this_grid();
  const int lane = threadIdx.x;
  const int block = blockIdx.x;
  double firstDecay = state->firstDecay, secondDecay = state->secondDecay;
  for (std::size_t begin = 0; begin < size; begin += batchSize) {
    const int count = size - begin < batchSize ? static_cast<int>(size - begin) : batchSize;
    const int offset = block * blockSize;
    const int blockMatches = count > offset + blockSize ? blockSize : count - offset;
    if (lane < blockMatches) exampleGradient(train[indices[begin + offset + lane]], state->weights, gradients[lane]);
    __syncthreads();
    for (int j = lane; j < weightCount; j += blockSize) {
      double gradient = 0.0;
      for (int row = 0; row < blockMatches; ++row) gradient += gradients[row][j];
      partials[block * weightCount + j] = gradient;
    }
    grid.sync();

    firstDecay *= 0.9;
    secondDecay *= 0.999;
    if (block == 0) {
      for (int j = lane; j < weightCount; j += blockSize) {
        double gradient = 0.0;
        for (int group = 0; group < blockCount; ++group) gradient += partials[group * weightCount + j];
        updateWeight(*state, j, gradient, count, epoch, firstDecay, secondDecay);
      }
    }
    grid.sync();
  }
  if (block == 0 && lane == 0) {
    state->firstDecay = firstDecay;
    state->secondDecay = secondDecay;
  }
}

}  // namespace

std::optional<Weights> trainCuda(const std::vector<Example>& train, const Weights& initial,
                                 std::mt19937_64 rng) {
  if (!cuda_detail::hasDevice()) return std::nullopt;
  int device = 0, cooperative = 0, multiprocessors = 0, activeBlocks = 0;
  check(cudaGetDevice(&device));
  check(cudaDeviceGetAttribute(&cooperative, cudaDevAttrCooperativeLaunch, device));
  if (!cooperative) return std::nullopt;
  check(cudaDeviceGetAttribute(&multiprocessors, cudaDevAttrMultiProcessorCount, device));
  const auto occupancy = cudaOccupancyMaxActiveBlocksPerMultiprocessor(&activeBlocks, trainEpoch, blockSize, 0);
  if (unsupported(occupancy)) return std::nullopt;
  check(occupancy);
  if (activeBlocks * multiprocessors < blockCount) return std::nullopt;

  DeviceBuffer<Example> deviceTrain;
  DeviceBuffer<std::size_t> deviceIndices;
  DeviceBuffer<OptimizerState> deviceState;
  DeviceBuffer<double> partials;
  if (!deviceTrain.allocate(train.size()) || !deviceIndices.allocate(train.size()) ||
      !deviceState.allocate(1) || !partials.allocate(blockCount * weightCount)) return std::nullopt;

  check(cudaMemcpy(deviceTrain.data, train.data(), train.size() * sizeof(Example), cudaMemcpyHostToDevice));
  auto state = startOptimizer(initial);
  check(cudaMemcpy(deviceState.data, &state, sizeof(state), cudaMemcpyHostToDevice));

  std::vector<std::size_t> indices(train.size());
  std::iota(indices.begin(), indices.end(), 0);
  std::size_t size = train.size();
  for (int epoch = 0; epoch < epochs; ++epoch) {
    std::shuffle(indices.begin(), indices.end(), rng);
    check(cudaMemcpy(deviceIndices.data, indices.data(), indices.size() * sizeof(std::size_t), cudaMemcpyHostToDevice));
    void* args[]{&deviceTrain.data, &deviceIndices.data, &size, &deviceState.data, &partials.data, &epoch};
    const auto status = cudaLaunchCooperativeKernel(trainEpoch, blockCount, blockSize, args);
    if (unsupported(status)) return std::nullopt;
    check(status);
  }
  check(cudaMemcpy(&state, deviceState.data, sizeof(state), cudaMemcpyDeviceToHost));
  Weights weights;
  std::copy_n(state.weights, weightCount, weights.begin());
  return weights;
}

}  // namespace project10::ratings::ranknet
