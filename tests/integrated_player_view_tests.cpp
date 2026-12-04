#include "project10/ratings/integrated.hpp"

#include <iostream>
#include <type_traits>

int main() {
  using namespace project10::ratings;
  IntegratedRating rating(4, {});
  const auto& players = rating.players();
  static_assert(std::is_same_v<decltype(players), const std::vector<project10::Player>&>);
  static_assert(noexcept(rating.players()));

  if (players.size() != 4) return 1;
  const auto* data = players.data();
  const auto before = rating.player(2);
  rating.observe({2, 0, 1}, 1);
  if (players.data() != data || players.size() != 4 || &rating.players() != &players ||
      players[2].mean == before.mean) {
    std::cerr << "The player view must retain its storage and reflect observations.\n";
    return 1;
  }
  for (int id = 0; id < 4; ++id) {
    const auto marginal = rating.player(id);
    if (players[id].id != id || players[id].mean != marginal.mean ||
        players[id].variance != marginal.variance) {
      std::cerr << "Player ID, position and marginal must agree.\n";
      return 1;
    }
  }
}
