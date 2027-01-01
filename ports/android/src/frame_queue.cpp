#include "frame_queue.h"
#include <format>
#include <utility>

namespace corncob::android {

void frame_queue::drawn(double const now) {
  if(given.empty()) return;
  if(std::exchange(told, false)) took = now - given.front();
  given.pop_front();
}

std::optional<std::string> frame_queue::note(double const now) {
  if(auto const late{std::exchange(took, std::nullopt)}) return std::format("what=gpu took={:.2f}", *late);
  if(told || given.empty() || now - given.front() < limit) return std::nullopt;
  told = true;
  return std::format("what=gpu late={:.2f}", limit);
}

} // namespace corncob::android
