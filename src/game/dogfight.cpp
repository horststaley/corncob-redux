#include "dogfight.h"

namespace corncob::game {

std::array<bool, 2> dogfight::advance(std::array<bool, 2> const &lost, bool const clock_tick) noexcept {
  std::array<bool, 2> again{};
  if(winner()) {
    if(clock_tick && !over()) ++ending;
    return again;
  }
  // Both are counted before anyone has won, so that neither gains by being the first.
  for(unsigned int const player : {0u, 1u}) {
    if(waits[player] != 0) {
      if(clock_tick) again[player] = --waits[player] == 0;
    } else if(lost[player]) {
      ++scores[1 - player];
      waits[player] = wait;
    }
  }
  if(winner()) again = {};
  return again;
}
void dogfight::retry(unsigned int const player) noexcept {
  waits[player] = 1;
}
unsigned int dogfight::wins(unsigned int const player) const noexcept {
  return scores[player];
}
bool dogfight::waiting(unsigned int const player) const noexcept {
  return waits[player] != 0;
}
std::optional<unsigned int> dogfight::winner() const noexcept {
  if(scores[0] == scores[1] || (scores[0] < wins_needed && scores[1] < wins_needed)) return std::nullopt;
  return scores[0] > scores[1] ? 0 : 1;
}
bool dogfight::over() const noexcept {
  return ending >= wait;
}

} // namespace corncob::game
