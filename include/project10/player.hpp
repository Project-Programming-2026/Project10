#pragma once

namespace project10 {

// レーティングとマッチングが共有する選手の状態。varianceは分散。
struct Player {
  int id;
  double mean;
  double variance;
};

}  // namespace project10
