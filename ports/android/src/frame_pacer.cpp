#include "frame_pacer.h"
#include <algorithm>
#include <cmath>
#include "exact_sums.h"

namespace corncob::android {

namespace {

double constexpr least_frames{59};                                             // A second.
double constexpr clock_restart{1};                                             // Seconds back that are no refresh out of order, but the clock begun again.

} // anonymous namespace

void frame_pacer::set_refresh(double const hertz) {
  rate = std::isfinite(hertz) && hertz > 0 ? hertz : 60;
  // Dividing by 59 never rounds up to a whole number: a rate just short of one is short by over half the least step there.
  steps = std::max(std::floor(rate / least_frames), 1.0);
}

bool frame_pacer::due(double const at) {
  if(!std::isfinite(at)) return false;
  bool const afresh{!latest || exact_sum{*latest, -at} > exact_sum{clock_restart, 0}};
  if(!afresh && at <= *latest) return false;
  latest = at;
  // By the time since the last frame, half a refresh early at the most: refreshes that come unevenly still count as they
  // should, a late one is made up for at once, and a rate that is a little off never adds up.
  if(!afresh && at - drawn < (steps - 0.5) / rate) return false;
  drawn = at;
  return true;
}

} // namespace corncob::android
