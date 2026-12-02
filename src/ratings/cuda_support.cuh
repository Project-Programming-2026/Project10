#pragma once

#include <cuda_runtime.h>

#include <stdexcept>
#include <string>

namespace project10::ratings::cuda_detail {

inline void check(cudaError_t status) {
  if (status != cudaSuccess)
    throw std::runtime_error(std::string("CUDA: ") + cudaGetErrorString(status));
}

inline bool unsupported(cudaError_t status) {
  return status == cudaErrorNoKernelImageForDevice || status == cudaErrorInvalidDeviceFunction ||
    status == cudaErrorNotSupported || status == cudaErrorCooperativeLaunchTooLarge;
}

inline bool hasDevice() {
  int count = 0;
  return cudaGetDeviceCount(&count) == cudaSuccess && count > 0;
}

template <typename T>
struct DeviceBuffer {
  T* data = nullptr;
  DeviceBuffer() = default;
  DeviceBuffer(const DeviceBuffer&) = delete;
  DeviceBuffer& operator=(const DeviceBuffer&) = delete;
  ~DeviceBuffer() { if (data) cudaFree(data); }

  bool allocate(std::size_t count) {
    const auto status = cudaMalloc(&data, count * sizeof(T));
    if (status == cudaErrorMemoryAllocation) return false;
    check(status);
    return true;
  }
};

}  // namespace project10::ratings::cuda_detail
