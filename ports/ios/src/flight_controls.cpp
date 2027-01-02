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

double constexpr margin{8.0};                                                  // Between the controls and the edges,
double constexpr gap{8.0};                                                     // and between one and the next.
double constexpr row_height{44.0};
// Between FAST and the weapons by it: twice the slack a button has, so that a thumb which just misses a weapon never holds it.
double constexpr fast_gap{16.0};

// On an iPad, or the unfolded Duo, there is room for all of it to be larger.
bool roomy_in(menu_place const &area) {
  return area.height >= 600.0;
}

// How large FAST is, in flight and on foot, but where the weapons by it have to be smaller: on a phone, or in a narrow window of
// a tablet, by the width, which the pop-out beside it needs too, and less on the lowest, as with Display Zoom.
double fast_size(menu_place const &area) {
  return roomy_in(area) && area.width >= 600.0 ? 96.0 : area.height < 340.0 ? 60.0 : std::clamp(area.width / 10, 66.0, 80.0);
}

// Where MORE's pop-out opens: from a place across, under the row, down to a foot, and as far right as FAST. In a narrow window
// that leaves it next to no width, and above FAST it has more, as far as the button beside the large one.
menu_place place_between(double const left, double const top, double const foot, menu_place const &fast, menu_place const &beside) {
  menu_place const by_fast{left, top, std::max(fast.left - gap - left, 0.0), std::max(foot - top, 0.0)};
  menu_place const above{left, top, std::max(beside.left - gap - left, 0.0), std::max(std::min(fast.top - gap, foot) - top, 0.0)};
  return by_fast.width < 2 * 44.0 + gap && std::min(above.width, above.height) > by_fast.width ? above : by_fast;
}

// The row along the top, from a place across to another: three at its left, one by the middle and two at its right.
std::array<menu_place, 6> lay_out_row(double const left, double const right, double const top) {
  double const width{right - left};
  double const button{std::clamp((width / 2 - 44.0) / 4, 44.0, 88.0)};
  auto along{[&](double const x){return menu_place{x, top + margin, button, row_height};}};
  double const middle{left + width / 2};
  double const step{button + gap};
  return {along(left + gap), along(left + gap + step), along(left + gap + 2 * step), along(middle + gap / 2), along(right - gap - step - button), along(right - gap - button)};
}

// Round buttons at the right thumb: a large one in the corner, and by it smaller ones to its left, between and above, with
// so many more above that. FAST is round too, up and to the left of the first two of those and as far from the one as from the
// other: a thumb gets there from the large one without passing over the rest. Where the gauges are below it and not below those,
// it alone is higher, and then further to the right, by the one between.
struct thumb_buttons {
  menu_place corner;
  menu_place beside;
  menu_place slanting;
  menu_place above;
  menu_place higher;                                                           // The first of those more.
  menu_place fast;
};

// As large as asked, or smaller, to a thumb's width at least, where they would otherwise go above the highest they may.
thumb_buttons lay_out_thumb(double const right, double const highest, double large, double small, double fast, unsigned int const more, auto const &floor_of) {
  double out{0.0};
  double slant{0.0};
  double fast_left{0.0};
  double fast_up{0.0};
  double fast_raised{0.0};
  double centre_x{0.0};
  double centre_y{0.0};
  auto settle{[&]{
    // Far enough out that each is clear of the large one and of the next, an eighth of a turn on.
    out = std::max((large + small) / 2 + gap, (small + gap) / (2 * std::sin(std::acos(-1.0) / 8)));
    slant = out * std::sqrt(0.5);
    double const apart{std::hypot(out - slant, slant)};
    double const beyond{std::sqrt(std::pow((fast + small) / 2 + fast_gap, 2) - apart * apart / 4)};
    fast_left = (out + slant) / 2 + beyond * slant / apart;
    fast_up = slant / 2 + beyond * (out - slant) / apart;
    centre_x = right - margin - large / 2;
    centre_y = std::min({floor_of(centre_x - large / 2, large) - large / 2, floor_of(centre_x - out - small / 2, small) - small / 2,
                         floor_of(centre_x - slant - small / 2, small) - small / 2 + slant});
    fast_raised = centre_y - std::min(centre_y - fast_up, floor_of(centre_x - fast_left - fast / 2, fast) - fast / 2);
    if(fast_raised > fast_up) fast_left = slant + std::sqrt(std::max(std::pow((fast + small) / 2 + fast_gap, 2) - std::pow(fast_raised - slant, 2), 0.0));
  }};
  settle();
  while(centre_y - out - small / 2 - more * (small + gap) < highest && large > 60.0) {
    large -= 2.0;
    small = std::max(small - 1.0, 44.0);
    fast -= 1.0;
    settle();
  }
  auto round{[](double const x, double const y, double const size){return menu_place{x - size / 2, y - size / 2, size, size};}};
  return {round(centre_x, centre_y, large), round(centre_x - out, centre_y, small), round(centre_x - slant, centre_y - slant, small), round(centre_x, centre_y - out, small),
          round(centre_x, centre_y - out - small - gap, small), round(centre_x - fast_left, centre_y - fast_raised, fast)};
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

std::string describe(stick_drag const &drag) {
  return std::format("control=stick forward={:.2f} back={:.2f} left={:.2f} right={:.2f} held={:.3f}", drag.forward, drag.backward, drag.left, drag.right, drag.held);
}

std::string describe(look_drag const &drag) {
  return std::format("control=drag left={:.0f} right={:.0f} up={:.0f} down={:.0f} held={:.3f}", drag.left, drag.right, drag.up, drag.down, drag.held);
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

void thumb_stick::measure(double const points) {
  reach = std::isfinite(points) ? std::max(points, 1.0) : 1.0;
}

stick_push thumb_stick::push_of(std::optional<int> const way) {
  if(!way) return {};
  return {.forward{*way >= 5}, .backward{*way >= 1 && *way <= 3}, .left{*way >= 3 && *way <= 5}, .right{*way <= 1 || *way == 7}};
}

void thumb_stick::count(grip &finger, double const now) {
  double const spent{std::max(now - finger.since, 0.0)};
  auto const pushed{push_of(finger.way)};
  if(pushed.forward) finger.done.forward += spent;
  if(pushed.backward) finger.done.backward += spent;
  if(pushed.left) finger.done.left += spent;
  if(pushed.right) finger.done.right += spent;
  finger.since = now;
}

bool thumb_stick::touch(double const x, double const y, double const now) {
  if((held && held->way) || !std::isfinite(x) || !std::isfinite(y)) return false;
  held = grip{.from_x{x}, .from_y{y}, .x{x}, .y{y}, .began{now}, .since{now}};
  return true;
}

void thumb_stick::move(double const x, double const y, double const now) {
  if(!held || !std::isfinite(x) || !std::isfinite(y)) return;
  held->x = x;
  held->y = y;
  double const across{x - held->from_x};
  double const down{y - held->from_y};
  auto way{held->way};
  if(std::hypot(across, down) < (way ? released : slack)) {
    way.reset();
  } else {
    double const turn{std::atan2(down, across) * 4 / std::acos(-1.0)};         // In eighths of a whole turn.
    if(!way || std::abs(std::remainder(turn - *way, 8.0)) > 0.5 + firmness / 45.0) way = (static_cast<int>(std::lround(turn)) + 8) % 8;
  }
  if(way == held->way) return;
  count(*held, now);
  held->way = way;
}

std::optional<stick_drag> thumb_stick::release(double const now) {
  if(!held) return std::nullopt;
  count(*held, now);
  auto ended{held->done};
  ended.held = now - held->began;
  held.reset();
  return ended;
}

stick_push thumb_stick::push() const {
  return held ? push_of(held->way) : stick_push{};
}

std::optional<thumb_stick::offset> thumb_stick::centre() const {
  return held ? std::optional{offset{held->from_x, held->from_y}} : std::nullopt;
}

thumb_stick::offset thumb_stick::knob() const {
  if(!held) return {};
  offset const moved{held->x - held->from_x, held->y - held->from_y};
  double const far{std::hypot(moved.x, moved.y)};
  return far <= reach ? moved : offset{moved.x * reach / far, moved.y * reach / far};
}

void look_slider::measure(double const width) {
  degrees = half_screen / (std::isfinite(width) ? std::max(width / 2, 100.0) : 100.0);
}

void look_slider::touch(finger_id const which, double const x, double const y, double const now) {
  if(std::isfinite(x) && std::isfinite(y)) down.push_back({.which{which}, .x{x}, .y{y}, .began{now}});
}

void look_slider::move(finger_id const which, double const x, double const y) {
  auto const held{std::ranges::find(down, which, &grip::which)};
  if(held == down.end() || !std::isfinite(x) || !std::isfinite(y)) return;
  if(!drags) {
    double const far{std::hypot(x - held->x, y - held->y)};
    if(far <= slop) return;
    // From nothing, rather than by the slop at once.
    drags = which;
    held->dragged = true;
    held->x += (x - held->x) * slop / far;
    held->y += (y - held->y) * slop / far;
  }
  double const right{(x - held->x) * degrees};
  double const up{(held->y - y) * degrees};
  held->x = x;
  held->y = y;
  if(drags != which) return;
  waiting.right += right;
  waiting.up += up;
  (right > 0 ? held->done.right : held->done.left) += std::abs(right);
  (up > 0 ? held->done.up : held->done.down) += std::abs(up);
}

std::optional<look_drag> look_slider::release(finger_id const which, double const now) {
  auto const held{std::ranges::find(down, which, &grip::which)};
  if(held == down.end()) return std::nullopt;
  auto ended{held->done};
  ended.held = now - held->began;
  bool const dragged{held->dragged};
  down.erase(held);
  if(drags == which) drags.reset();
  return dragged ? std::optional{ended} : std::nullopt;
}

std::vector<look_drag> look_slider::release_all(double const now) {
  std::vector<look_drag> ended;
  while(!down.empty()) {
    if(auto const one{release(down.back().which, now)}) ended.push_back(*one);
  }
  return ended;
}

view_drag look_slider::take() {
  return std::exchange(waiting, {});
}

void look_slider::put_back(view_drag const &undone) {
  waiting.right += undone.right;
  waiting.up += undone.up;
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

button_grid lay_out_grid(menu_place const &place, std::size_t const count, double const size, double const gap, std::optional<double> const about) {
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
  if(about) grid.left = std::max(std::min(*about - whole.width / 2, place.left + place.width - whole.width), place.left);
  grid.top = place.top + (height - whole.height) / 2;
  return grid;
}

flight_layout lay_out_flight(menu_place const &area, std::optional<menu_place> const &gauges) {
  double const right{area.left + area.width};
  double const foot{area.top + area.height};
  // How far down a place may reach: to the gauges, where it is over them, or else the area's foot.
  auto floor_of{[&](double const left, double const width){
    bool const over_gauges{gauges && overlap_across({left, 0, width, 0}, *gauges)};
    return (over_gauges ? std::max(std::min(gauges->top, foot), area.top) : foot) - margin;
  }};
  bool const roomy{roomy_in(area)};
  flight_layout places;
  double const track{roomy ? 76.0 : 60.0};
  double const track_left{area.left + margin};
  double const track_foot{floor_of(track_left, track)};
  // The row is along the top, over everything, but beside the throttle where the gauges leave little height, as on the
  // smallest iPhones.
  double const below_row{area.top + margin + row_height + margin};
  bool const beside{track_foot - below_row < 240.0};
  places.row = lay_out_row(beside ? track_left + track : area.left, right, area.top);

  double const track_top{std::max(beside ? area.top + margin : below_row, track_foot - 360.0)};
  places.throttle = {track_left, track_top, track, std::max(track_foot - track_top, 0.0)};
  double const inset{3.0};
  places.knob = roomy ? 44.0 : 34.0;
  places.idle = track_foot - inset - throttle_slider::deepest - places.knob / 2;
  places.travel = std::max(places.idle - (track_top + inset + places.knob / 2), 1.0);

  // The guns in the corner, and round them the missile to the left, the bomb above and the cannon between, all raised until
  // none is over the gauges, and smaller where those leave too little height for them under the row, as with Display Zoom.
  auto const weapons{lay_out_thumb(right, below_row, roomy ? 132.0 : beside ? 84.0 : 92.0, roomy ? 80.0 : beside ? 52.0 : 58.0, fast_size(area), 0, floor_of)};
  places.guns = weapons.corner;
  places.missile = weapons.beside;
  places.cannon = weapons.slanting;
  places.bomb = weapons.above;
  places.fast = weapons.fast;

  // The rudder beside the throttle, its foot level with the throttle's where the gauges let it be.
  double const rudder_left{track_left + track + 2 * gap};
  double const rudder_width{std::clamp(places.missile.left - rudder_left - 2 * gap, 0.0, roomy ? 240.0 : 180.0)};
  double const rudder_foot{std::min(track_foot, floor_of(rudder_left, rudder_width))};
  // Lower where the pop-out over it would otherwise have too little height for two rows of buttons.
  double const rudder_height{std::clamp(rudder_foot - below_row - 2 * (44.0 + gap), 44.0, roomy ? 60.0 : 52.0)};
  places.rudder = {rudder_left, rudder_foot - rudder_height, rudder_width, rudder_height};

  // The pop-out clear of them all, so that everything can still be worked while it is open.
  double const between_left{track_left + track + gap};
  places.between = place_between(between_left, below_row, places.rudder.top - gap, places.fast, places.missile);
  places.middle = (between_left + places.missile.left - gap) / 2;
  places.cell = roomy ? 76.0 : beside ? 44.0 : 56.0;
  return places;
}

walk_layout lay_out_walk(menu_place const &area) {
  double const right{area.left + area.width};
  double const foot{area.top + area.height - margin};
  double const below_row{area.top + margin + row_height + margin};
  bool const roomy{roomy_in(area) && area.width >= 600.0};
  bool const low{foot - below_row < 300.0};
  walk_layout places;
  auto const row{lay_out_row(area.left, right, area.top)};
  places.row = {row[0], row[3], row[4], row[5]};

  // The pistol where the guns are in flight, and by it jumping, dropping through a platform and planting the charge, with what
  // sets that off above, no neighbour of the pistol's.
  auto const acts{lay_out_thumb(right, below_row, roomy ? 132.0 : low ? 84.0 : 92.0, roomy ? 80.0 : low ? 52.0 : 58.0, fast_size(area), 1, [&](double, double){return foot;})};
  places.fire = acts.corner;
  places.jump = acts.beside;
  places.drop = acts.slanting;
  places.plant = acts.above;
  places.boom = acts.higher;
  places.fast = acts.fast;

  // The stick in the other corner, a little in from the edges, so that a thumb can push it every way.
  double const inwards{roomy ? 28.0 : 12.0};
  double const across{places.jump.left - area.left - 2 * gap};
  double const ring{std::max(std::min({roomy ? 168.0 : low ? 112.0 : 128.0, across - margin - inwards, foot - below_row - inwards}), 44.0)};
  places.stick = {area.left + margin + inwards, foot - inwards - ring, ring, ring};
  double const reach_across{std::min(std::max(area.width * 0.36, places.stick.left + ring - area.left + gap), across)};
  double const reach_top{std::max(places.stick.top - ring * 0.6, below_row)};
  places.stick_reach = {area.left, reach_top, std::max(reach_across, 0.0), std::max(foot - reach_top, 0.0)};

  double const between_left{places.stick.left + ring + gap};
  places.between = place_between(between_left, below_row, foot, places.fast, places.jump);
  places.middle = (between_left + places.jump.left - gap) / 2;
  places.cell = roomy ? 76.0 : low ? 44.0 : 56.0;
  double const hint_width{std::min(roomy ? 380.0 : 300.0, std::max(area.width - 2 * margin, 0.0))};
  places.hint = {area.left + (area.width - hint_width) / 2, below_row, hint_width, roomy ? 40.0 : 32.0};
  return places;
}

double guide_from_top(menu_place const &clear, menu_place const &area) {
  double constexpr box{0.15};                                                  // The radio box's top is 48 of its picture's 350 down.
  auto const hint{lay_out_walk(area).hint};
  return std::max((hint.top + hint.height + gap / 2 - clear.top) / std::max(clear.height, 1.0), box);
}

} // namespace corncob::ios
