#include "metal/chip_watch.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

namespace corncob::metal {

chip_watch::chip_watch(double const limit) : limit{limit} {
  if(!std::isfinite(limit) || limit <= 0) throw std::invalid_argument{"the limit of a wait for the graphics chip must be more than 0 seconds"};
}

void chip_watch::ran_out(std::string_view const wait, double const waited, double const now) {
  if(late) return;
  late = true;
  late_since = now;
  completed_then = completions->load();
  notes.push_back(std::format("state=late wait={} waited={:.3f}", wait, waited));
}

bool chip_watch::behind(double const now) {
  if(late && completions->load() != completed_then) {
    late = false;
    notes.push_back(std::format("state=back after={:.3f}", std::max(now - late_since, 0.0)));
  }
  return late;
}

std::vector<std::string> chip_watch::take_notes() {
  return std::exchange(notes, {});
}

} // namespace corncob::metal
