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
  // Handlers go on counting meanwhile. One that isn't in this yet makes the count differ from it, so none after goes unseen.
  completed_then = completions->load();
  notes.push_back(std::format("state=late wait={} waited={:.3f}", wait, waited));
}

bool chip_watch::behind(double const now) {
  // Read before the pictures lost, which their handlers add to first: a completion seen here is never of one not yet seen there.
  unsigned int const completed{completions->load()};
  // Once, for the note too: one that isn't lost may end the run meanwhile.
  if(unsigned int const run{lost->load()}; run >= lost_limit) {
    if(!late) {
      late = true;
      late_since = now;
      notes.push_back(std::format("state=late wait=screen lost={}", run));
    }
    return true;
  }
  if(late && (completed != completed_then || completed == expected)) {
    late = false;
    notes.push_back(std::format("state=back after={:.3f}", std::max(now - late_since, 0.0)));
  }
  return late;
}

bool chip_watch::tries(double const now) {
  if(!losing() || now < next_try) return false;
  next_try = now + 1;
  return true;
}

std::vector<std::string> chip_watch::take_notes() {
  return std::exchange(notes, {});
}

} // namespace corncob::metal
