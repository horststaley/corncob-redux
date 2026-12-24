#include "menu_settings.h"
#include <algorithm>
#include <utility>

namespace corncob::ios {

namespace {

// The sensitivities TILT steps through; 0 turns tilt off.
std::array<double, 6> constexpr sensitivities{0.0, 0.5, 0.75, 1.0, 1.5, 2.0};

} // anonymous namespace

std::array<settings_place, 3> settings_places(double const left, double const top, double const size) {
  /// Lower than the other buttons, so that the three end above the arrows, and narrow enough to keep off the menus' text
  double const gap{size * 0.2};
  double const height{size * 0.8};
  std::array<settings_place, 3> places{};
  for(double y{top + gap}; auto &place : places) {
    place = {left + gap, y, size * 1.25, height};
    y += height + gap;
  }
  return places;
}

void settings_guard::shown(double const now) {
  shown_at = now;
}

bool settings_guard::meant(double const began, double const lifted) const {
  return shown_at && began - *shown_at >= settling && lifted - began <= longest;
}

std::optional<double> tilt_steps::tap(double const sensitivity, double const now) {
  auto const asked{std::exchange(asked_at, std::nullopt)};
  auto const next{std::ranges::upper_bound(sensitivities, sensitivity)};
  if(next != sensitivities.end()) return *next;
  if(asked && now - *asked <= asks_for) return sensitivities.front();
  asked_at = now;
  return std::nullopt;
}

} // namespace corncob::ios
