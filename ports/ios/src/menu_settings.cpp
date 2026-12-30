#include "menu_settings.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace corncob::ios {

namespace {

// The sensitivities TILT steps through; 0 turns tilt off.
std::array<double, 6> constexpr sensitivities{0.0, 0.5, 0.75, 1.0, 1.5, 2.0};
double constexpr thumb{44.0};                                                  // The least anything to tap may measure.
double constexpr legible{0.75};                                                // The least a unit may, for letters to be read.

} // anonymous namespace

menu_layout lay_out_menus(menu_place const &area) {
  /// Columns while they leave the menu wide enough for its words to be read
  double const size{std::clamp(area.height / 6.0, thumb, 76.0)};
  double const across{area.width - 2.6 * size};
  double const right{area.left + area.width};
  double const foot{area.top + area.height};
  if(std::min(across / 640.0, area.height / 400.0) >= legible) {
    double const gap{size * 0.2};
    double const step{size + gap};
    double const near{area.left + gap};
    double const far{right - step};
    auto rising{[&](double const x, int const n){return menu_place{x, foot - (n + 1) * step, size, size};}};
    // The settings are lower than the other buttons, so that the three end above the arrows.
    auto setting{[&](int const n){return menu_place{near, area.top + gap + n * step, size, size * 0.8};}};
    return {
      .menu{area.left + 1.3 * size, area.top, across, area.height},
      .up{rising(near, 1)},
      .down{rising(near, 0)},
      .left{rising(near, 3)},
      .right{rising(near, 2)},
      .accept{rising(far, 0)},
      .back{rising(far, 1)},
      .keyboard{far, area.top + gap, size, size},
      .settings{setting(0), setting(1), setting(2)},
    };
  }
  double const gap{thumb * 0.2};
  double const step{thumb + gap};
  auto along{[&](double const x){return menu_place{x, foot - step, thumb, thumb};}};
  auto from_left{[&](int const n){return along(area.left + gap + n * step);}};
  auto from_right{[&](int const n){return along(right - (n + 1) * step);}};
  return {
    .menu{area.left, area.top, area.width, area.height - step - gap},
    .up{from_left(0)},
    .down{from_left(1)},
    .left{from_left(2)},
    .right{from_left(3)},
    .accept{from_right(0)},
    .back{from_right(1)},
    .keyboard{from_right(2)},
    .settings{from_left(2), from_left(3), from_left(4)},
  };
}

menu_place lay_out_picture(menu_place const &area, double const width, double const height, double const scale) {
  /// NEXT may stand over the last corner of it, where the pictures have nothing
  auto const buttons{lay_out_menus(area)};
  auto const &beside{buttons.menu};
  double constexpr corner{0.06};                                               // How much of its width or height that may be.
  if(width <= 0.0 || height <= 0.0 || scale <= 0.0) return beside;
  auto middle{[&](double const room, double const taken){return std::floor((room - taken) * scale / 2.0) / scale;}};
  for(double pixels{std::floor(std::min(area.width * scale / width, area.height * scale / height))}; pixels / scale > std::min(beside.width / width, beside.height / height); --pixels) {
    double const across{pixels / scale * width};
    double const down{pixels / scale * height};
    menu_place const place{area.left + middle(area.width, across), area.top + middle(area.height, down), across, down};
    if(place.left + across - buttons.accept.left <= corner * across || place.top + down - buttons.accept.top <= corner * down) return place;
  }
  return beside;
}

double unit_of(menu_place const &menu) {
  return std::min(menu.width / 640.0, menu.height / 400.0);
}

graphics::menu_screen fill_screen(double const width, double const height, menu_place const &area) {
  /// Its letters are as large as an original page's beside the buttons, whose places these pages have for their own, or larger
  /// where those are too small to read, as on an iPhone with Display Zoom
  auto const menu{lay_out_menus(area).menu};
  double const unit{std::max(unit_of(menu), std::min(unit_of(area), legible))};
  if(unit <= 0.0) return {};                                                   // The app's view has no size yet.
  auto units{[&](double const points){return static_cast<int>(std::lround(points / unit));}};
  auto within{[&](double const points){return static_cast<int>(points / unit);}};
  return {
    .height{within(area.height)},
    .left{units(area.left)},
    .top{units(area.top)},
    .across{units(width)},
    .down{units(height)},
    .thumb{static_cast<int>(std::ceil(thumb / unit))},
    .width{within(area.width)},
    .aside{static_cast<int>(std::ceil((menu.left - area.left) / unit))},
    .below{static_cast<int>(std::ceil((area.height - menu.height) / unit))},
  };
}

std::string tell_taps(std::string_view const page, double const width, double const height, std::span<tap_target const> const targets) {
  auto told{std::format("on {} of {:.0f}x{:.0f} points", page, width, height)};
  for(auto const &[name, x, y] : targets) told += std::format("; {} {:.1f} {:.1f}", name, x, y);
  return told;
}

void settings_guard::hidden() {
  shown_at.reset();
}

void settings_guard::seen(double const now) {
  if(!shown_at) shown_at = now;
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
