#include "scene_gate.h"
#include <format>
#include <utility>

namespace corncob::android {

std::optional<int> scene_gate::draws(ios::pad_context const next, double const now) {
  if(scene == next) return std::nullopt;
  scene = next;
  // Scenes that change while the buttons are late don't hold the frames back for longer.
  if(drawn == asked) since = now;
  return ++asked;
}

void scene_gate::shown(int const number, double const now) {
  if(number <= drawn || number > asked) return;
  drawn = number;
  if(drawn == asked && std::exchange(told, false)) took = now - since;
}

std::optional<std::string> scene_gate::note(double const now) {
  if(auto const late{std::exchange(took, std::nullopt)}) return std::format("what=buttons took={:.2f}", *late);
  if(told || drawn == asked || !open(now)) return std::nullopt;
  told = true;
  return std::format("what=buttons late={:.2f}", limit);
}

} // namespace corncob::android
