#pragma once

#include <array>
#include <optional>

namespace corncob::game {

// The score of a dogfight between two players. Whoever loses their aircraft, shot down, crashed or left, gives the other a
// win, and starts again after a wait. Both losing theirs in one step both win one. The first to five wins has won, unless
// the other has as many: then the next win decides.
class dogfight {
public:
  static unsigned int constexpr wins_needed{5};
  static unsigned int constexpr wait{87};                                      // Clock ticks, about three seconds.
  // The damage at which an aircraft breaks up: two missiles do about 11 each, guns 5 for each second on their mark, and a
  // bomb or the other aircraft far more.
  static unsigned int constexpr fatal_damage{20};

private:
  std::array<unsigned int, 2> scores{};
  std::array<unsigned int, 2> waits{};                                         // Until each player starts again; none while they fly.
  unsigned int ending{0};                                                      // Since the last win, which is looked on at as long as any other.

public:
  // Counts a step: who has no aircraft fit to fly after it, and whether the clock ticked in it. Gives who starts again now.
  std::array<bool, 2> advance(std::array<bool, 2> const &lost, bool clock_tick) noexcept;
  // Has a player who could not start again try at the next tick.
  void retry(unsigned int player) noexcept;
  unsigned int wins(unsigned int player) const noexcept;
  // Whether a player has lost their aircraft and not started again.
  bool waiting(unsigned int player) const noexcept;
  std::optional<unsigned int> winner() const noexcept;
  // Won, and looked on at long enough: nothing counts any more.
  bool over() const noexcept;
};

} // namespace corncob::game
