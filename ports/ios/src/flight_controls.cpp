#include "flight_controls.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace corncob::ios {

namespace {

// How far a movement is over, -1 to 1, from nothing within the slack to all of it at the reach.
double over(double const moved, double const slack, double const reach) {
  double const beyond{std::max(std::abs(moved) - slack, 0.0)};
  return std::copysign(std::min(beyond / (reach - slack), 1.0), moved);
}

bool overlap_across(menu_place const &one, menu_place const &other) {
  return one.left < other.left + other.width && other.left < one.left + one.width;
}

} // anonymous namespace

std::vector<std::string> describe(throttle_drag const &drag) {
  std::vector<std::string> lines{std::format("control=throttle from={} to={} held={:.3f}", drag.from, drag.to, drag.held)};
  if(drag.braked > 0) lines.push_back(std::format("control=brakes held={:.3f} steer={:.2f}", drag.braked, drag.steered));
  return lines;
}

std::string describe(rudder_drag const &drag) {
  return std::format("control=rudder left={:.2f} right={:.2f} held={:.3f}", drag.left, drag.right, drag.held);
}

void throttle_slider::measure(double const points) {
  // No longer than what a setting's worth of can still be divided by.
  travel = std::isfinite(points) ? std::clamp(points, 1.0, 1e300) : 1.0;
}

bool throttle_slider::touch(double const x, double const y, double const now) {
  if((held && held->dragging) || !std::isfinite(x) || !std::isfinite(y)) return false;
  if(held) lift(held->x, held->y, now);
  held = grip{.x{x}, .y{y}, .from_y{y}, .began{now}};
  return true;
}

void throttle_slider::move(double const x, double const y, double const /*now*/) {
  if(!held || !std::isfinite(x) || !std::isfinite(y)) return;
  held->x = x;
  held->y = y;
  if(double const steer{steer_of(*held)}; std::abs(steer) > std::abs(held->steered)) held->steered = steer;
  // It drags from here on, even if it is back by the next frame.
  if(double const moved{y - held->from_y}; !held->dragging && std::abs(moved) > slop) {
    held->dragging = true;
    held->from_y += std::copysign(slop, moved);                                // It moves from nothing, rather than by the slop at once.
  }
}

void throttle_slider::lift(double const x, double const y, double const now) {
  if(!held) return;
  move(x, y, now);
  brake(*held, false, now);
  held->lifted_at = now;
  // Of two that have lifted since the last frame, the one that dragged counts, rather than a tap after it.
  if(!gone || !gone->dragging) gone = held;
  held.reset();
}

std::optional<throttle_drag> throttle_slider::cancel(double const now) {
  if(held) lift(held->x, held->y, now);
  if(!gone) return std::nullopt;
  auto const ended{summary(*gone, gone->lifted_at)};
  gone.reset();
  return ended;
}

double throttle_slider::steer_of(grip const &finger) const {
  return finger.braking ? over(finger.x - finger.steer_x, steer_slack, steer_reach) : 0.0;
}

void throttle_slider::brake(grip &finger, bool const on, double const now) {
  if(on == finger.braking) return;
  finger.braking = on;
  if(on) {
    finger.brakes_since = now;
    finger.steer_x = finger.x;
  } else {
    finger.braked += now - finger.brakes_since;
  }
}

throttle_drag throttle_slider::summary(grip const &finger, double const now) const {
  // What a key does over a finger at rest is no drag of it.
  unsigned int const from{finger.from.value_or(setting)};
  return {.from{from}, .to{finger.dragging ? setting : from}, .held{now - finger.began}, .braked{finger.braked}, .steered{finger.steered}};
}

void throttle_slider::drag(grip &finger, unsigned int const engine, unsigned int const most) {
  /// Leaves the setting where the finger's movement since the last frame takes it
  setting = engine;
  if(!finger.from) finger.from = engine;
  if(!finger.dragging) return;
  // Changed by something else since, never taken up, or only now dragged: the drag goes on from what the engine has.
  if(!finger.asked || engine != *finger.asked) finger.level = engine;
  double const idle{idle_throttle};
  double const highest{std::max<double>(most, idle)};
  double const unit{(full_throttle - idle) / travel};
  double const up{finger.from_y - finger.y};
  double const before{finger.level};
  finger.from_y = finger.y;
  // Up lets the brakes go before it opens the throttle, and down closes that before it pulls on them. What is left over at
  // either end is dropped, so that turning back acts at once.
  if(up > 0) {
    double const released{std::min(up, finger.pull)};
    finger.pull -= released;
    if(up > released) finger.level = std::min(finger.level + (up - released) * unit, highest);
  } else if(up < 0) {
    double const closed{finger.pull > 0 ? 0.0 : std::min(-up, std::max(finger.level - idle, 0.0) / unit)};
    finger.level = std::max(finger.level - closed * unit, idle);
    finger.pull = std::min(finger.pull - up - closed, deepest);
  }
  if(finger.level != before) setting = static_cast<unsigned int>(std::lround(std::clamp(finger.level, idle, highest)));
  finger.asked = setting;
}

throttle_slider::outcome throttle_slider::frame(unsigned int const engine, unsigned int const most, double const now) {
  setting = engine;
  outcome result;
  // One finger may have lifted and the next gone down since the last frame.
  if(gone) {
    drag(*gone, setting, most);
    result.ended = summary(*gone, gone->lifted_at);
    gone.reset();
  }
  if(held) {
    drag(*held, setting, most);
    if(held->dragging) brake(*held, held->pull >= (held->braking ? brakes_off : brakes_on), now);
  }
  if(setting != engine) result.setting = setting;
  return result;
}

bool throttle_slider::touched() const {
  return held.has_value();
}

bool throttle_slider::braking() const {
  return held && held->braking;
}

double throttle_slider::pulled() const {
  return held ? held->pull : 0.0;
}

double throttle_slider::steering() const {
  return held ? steer_of(*held) : 0.0;
}

void rudder_slider::measure(double const points) {
  reach = std::isfinite(points) ? std::max(points, slack + 1.0) : slack + 1.0;
}

bool rudder_slider::touch(double const x, double const now) {
  if((held && value() != 0) || !std::isfinite(x)) return false;
  held = grip{.from{x}, .x{x}, .began{now}};
  return true;
}

void rudder_slider::move(double const x) {
  if(!held || !std::isfinite(x)) return;
  held->x = x;
  double const now{value()};
  held->left = std::max(held->left, -now);
  held->right = std::max(held->right, now);
}

std::optional<rudder_drag> rudder_slider::release(double const now) {
  if(!held) return std::nullopt;
  rudder_drag const ended{.left{held->left}, .right{held->right}, .held{now - held->began}};
  held.reset();
  return ended;
}

bool rudder_slider::touched() const {
  return held.has_value();
}

double rudder_slider::value() const {
  return held ? over(held->x - held->from, slack, reach) : 0.0;
}

unsigned int missiles_ready(unsigned int const heat) {
  /// Each adds 5, and 1 is taken away between them, before the next may go at 16 or less
  unsigned int const cooled{heat == 0 ? 0 : heat - 1};
  return cooled > 16 ? 0 : (16 - cooled) / 4 + 1;
}

unsigned int rounds_ready(unsigned int const heat) {
  /// Each adds 2, and 1 is taken away between them, before the next may go at 32 or less
  unsigned int const cooled{heat == 0 ? 0 : heat - 1};
  return cooled > 32 ? 0 : 32 - cooled + 1;
}

menu_place button_grid::place(std::size_t const index) const {
  std::size_t const columns{std::max<std::size_t>(across, 1)};
  return {left + static_cast<double>(index % columns) * (cell + gap), top + static_cast<double>(index / columns) * (cell + gap), cell, cell};
}

menu_place button_grid::whole() const {
  return {left, top, static_cast<double>(across) * (cell + gap) - gap, static_cast<double>(down) * (cell + gap) - gap};
}

button_grid lay_out_grid(menu_place const &place, std::size_t const count, double const size, double const gap) {
  double const width{std::max(place.width, size)};
  double const height{std::max(place.height, size)};
  // No more than there are buttons, and one where the width is no number.
  double const fit{(width + gap) / (size + gap)};
  std::size_t const most_across{fit >= 1 ? static_cast<std::size_t>(std::min(fit, static_cast<double>(std::max<std::size_t>(count, 1)))) : 1};
  auto across_in{[&](std::size_t const down){return std::max<std::size_t>(1, (count + down - 1) / down);}};
  auto cell_in{[&](std::size_t const down){
    return std::min({size, (width + gap) / static_cast<double>(across_in(down)) - gap, (height + gap) / static_cast<double>(down) - gap});
  }};
  std::size_t down{std::max<std::size_t>(1, (count + most_across - 1) / most_across)};
  // Where the height is what they lack, fewer rows of more may leave them larger.
  while(down > 1 && cell_in(down - 1) > cell_in(down)) --down;
  std::size_t const across{across_in(down)};
  double const cell{cell_in(down)};
  button_grid grid{.left{0}, .top{0}, .cell{cell}, .gap{gap}, .across{across}, .down{down}};
  auto const whole{grid.whole()};
  grid.left = place.left + (width - whole.width) / 2;
  grid.top = place.top + (height - whole.height) / 2;
  return grid;
}

flight_layout lay_out_flight(menu_place const &area, std::optional<menu_place> const &gauges) {
  double const right{area.left + area.width};
  double const foot{area.top + area.height};
  double const margin{8.0};
  // How far down a place may reach: to the gauges, where it is over them, or else the area's foot.
  auto floor_of{[&](double const left, double const width){
    bool const over_gauges{gauges && overlap_across({left, 0, width, 0}, *gauges)};
    return (over_gauges ? std::max(std::min(gauges->top, foot), area.top) : foot) - margin;
  }};
  // On an iPad, or the unfolded Duo, there is room for all of it to be larger.
  bool const roomy{area.height >= 600.0};
  flight_layout places;
  double const row_height{44.0};
  double const track{roomy ? 76.0 : 60.0};
  double const track_left{area.left + margin};
  double const track_foot{floor_of(track_left, track)};
  // The row is along the top, over everything, but beside the throttle where the gauges leave little height, as on the
  // smallest iPhones.
  double const below_row{area.top + margin + row_height + margin};
  bool const beside{track_foot - below_row < 240.0};
  double const row_left{beside ? track_left + track : area.left};
  double const row_width{right - row_left};
  double const gap{8.0};
  double const button{std::clamp((row_width / 2 - 44.0) / 4, 44.0, 88.0)};
  auto along{[&](double const x){return menu_place{x, area.top + margin, button, row_height};}};
  double const middle{row_left + row_width / 2};
  double const step{button + gap};
  places.row = {along(row_left + gap), along(row_left + gap + step), along(row_left + gap + 2 * step), along(middle - gap / 2 - button), along(middle + gap / 2),
                along(right - gap - step - button), along(right - gap - button)};

  double const track_top{std::max(beside ? area.top + margin : below_row, track_foot - 360.0)};
  places.throttle = {track_left, track_top, track, std::max(track_foot - track_top, 0.0)};
  double const inset{3.0};
  places.knob = roomy ? 44.0 : 34.0;
  places.idle = track_foot - inset - throttle_slider::deepest - places.knob / 2;
  places.travel = std::max(places.idle - (track_top + inset + places.knob / 2), 1.0);

  // The guns in the corner, and round them the missile to the left, the bomb above and the cannon between, all raised
  // until none is over the gauges.
  double guns{roomy ? 132.0 : beside ? 84.0 : 92.0};
  double small{roomy ? 80.0 : beside ? 52.0 : 58.0};
  double out{0.0};
  double slant{0.0};
  double centre_x{0.0};
  double centre_y{0.0};
  auto settle{[&]{
    // Far enough out that each is clear of the guns and of the next, an eighth of a turn on.
    out = std::max((guns + small) / 2 + gap, (small + gap) / (2 * std::sin(std::acos(-1.0) / 8)));
    slant = out * std::sqrt(0.5);
    centre_x = right - margin - guns / 2;
    centre_y = std::min({floor_of(centre_x - guns / 2, guns) - guns / 2, floor_of(centre_x - out - small / 2, small) - small / 2,
                         floor_of(centre_x - slant - small / 2, small) - small / 2 + slant});
  }};
  settle();
  // Smaller, to a thumb's width at least, where the gauges leave too little height for them under the row, as with
  // Display Zoom.
  while(centre_y - out - small / 2 < below_row && guns > 60.0) {
    guns -= 2.0;
    small = std::max(small - 1.0, 44.0);
    settle();
  }
  auto round{[](double const x, double const y, double const size){return menu_place{x - size / 2, y - size / 2, size, size};}};
  places.guns = round(centre_x, centre_y, guns);
  places.missile = round(centre_x - out, centre_y, small);
  places.cannon = round(centre_x - slant, centre_y - slant, small);
  places.bomb = round(centre_x, centre_y - out, small);

  // The rudder beside the throttle, its foot level with the throttle's where the gauges let it be.
  double const rudder_left{track_left + track + 2 * gap};
  double const rudder_width{std::clamp(places.missile.left - rudder_left - 2 * gap, 0.0, roomy ? 240.0 : 180.0)};
  double const rudder_foot{std::min(track_foot, floor_of(rudder_left, rudder_width))};
  // Lower where the pop-out over it would otherwise have too little height for two rows of buttons.
  double const rudder_height{std::clamp(rudder_foot - below_row - 2 * (44.0 + gap), 44.0, roomy ? 60.0 : 52.0)};
  places.rudder = {rudder_left, rudder_foot - rudder_height, rudder_width, rudder_height};

  // The pop-out clear of them all, so that everything can still be worked while it is open.
  double const between_left{track_left + track + gap};
  places.between = {between_left, below_row, std::max(places.missile.left - gap - between_left, 0.0), std::max(places.rudder.top - gap - below_row, 0.0)};
  places.cell = roomy ? 76.0 : beside ? 44.0 : 56.0;
  return places;
}

} // namespace corncob::ios
