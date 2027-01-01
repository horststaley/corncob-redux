#include "pad_drawing.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <utility>
#include <vector>

namespace corncob::android {

namespace {

using ios::full_throttle;
using ios::idle_throttle;
using ios::menu_place;
using ios::outline_step;
using ios::weapon_drawing;

argb constexpr coloured(double const red, double const green, double const blue, double const alpha) {
  auto part{[](double const of){return static_cast<argb>(of * 255.0 + 0.5);}};
  return part(alpha) << 24 | part(red) << 16 | part(green) << 8 | part(blue);
}
argb constexpr grey(double const white, double const alpha) {
  return coloured(white, white, white, alpha);
}
argb constexpr amber(double const alpha) {
  return coloured(0.95, 0.6, 0.1, alpha);
}
// A control's track or button: dark enough for its white to be read over sand and snow.
argb constexpr shade{grey(0.1, 0.6)};
argb constexpr edge{grey(1.0, 0.75)};
argb constexpr ink{coloured(0.05, 0.1, 0.25, 1.0)};                            // On a knob.

argb faded(argb const colour, double const by) {
  return static_cast<argb>((colour >> 24) * by + 0.5) << 24 | (colour & 0xffffffU);
}

void draw_key(ios::pad_key const &key, bool const down, pad_canvas &canvas) {
  auto const &at{key.frame};
  double const side{std::min(at.width, at.height)};
  // Held, light; on, such as the flaps down, amber; otherwise dark.
  canvas.box(at, side * (key.quiet ? 0.5 : 0.25), down ? grey(0.85, 0.55) : key.lit ? amber(0.6) : grey(0.15, 0.35), grey(1.0, key.lit ? 0.95 : 0.6), key.lit ? 2.5 : 1.5);
  canvas.words(key.label, {at.left + 3, at.top, at.width - 6, at.height}, std::max(10.0, side * (key.quiet ? 0.3 : 0.24)), 8, grey(1.0, 0.9), true);
}

void draw_throttle(ios::pad const &pad, pad_canvas &canvas) {
  auto const &places{*pad.flying()};
  auto const &track{places.throttle};
  auto const &engine{pad.engine()};
  double const corner{std::min(track.width, track.height) * 0.3};
  canvas.box(track, corner, shade, edge, 1.5);
  // Where the knob's middle is at a setting.
  auto height_of{[&](unsigned int const setting){
    double const open{std::clamp((static_cast<double>(setting) - idle_throttle) / (full_throttle - idle_throttle), 0.0, 1.0)};
    return places.idle - open * places.travel;
  }};
  double const idle{height_of(idle_throttle)};
  double const at{height_of(engine.throttle)};
  double const inner{track.width - 10};
  // Down to the mark, behind the knob; at idle there is none for a pulled knob to uncover.
  if(at < idle) canvas.box({track.left + 5, at, inner, idle + places.knob / 2 - at}, 0, coloured(0.45, 0.75, 1.0, 0.6), 0, 0);
  // Over what damage has taken from the engine.
  double const lost_from{track.top + places.knob / 2 + 3};
  double const lost_to{height_of(engine.most)};
  if(lost_to > lost_from) canvas.box({track.left + 5, lost_from, inner, lost_to - lost_from}, 0, coloured(0.8, 0.1, 0.1, 0.45), 0, 0);
  double const mark{idle + places.knob / 2 + 2};
  canvas.box({track.left + 6, mark, track.width - 12, 2}, 0, grey(1.0, 0.8), 0, 0);
  canvas.words("FULL", {track.left + 3, track.top + 3, track.width - 6, places.knob}, 11, 7, grey(1.0, 1.0));
  // The brakes' part of the track is darker still, as amber is hard to read on grey.
  menu_place const brake{track.left + 3, mark + 2, track.width - 6, std::max(track.top + track.height - mark - 5, 0.0)};
  canvas.box(brake, std::max(corner - 3, 0.0), grey(0.0, 0.6), 0, 0);
  canvas.words("BRAKE", brake, 12, 7, amber(1.0));
  // Pulled, the knob is below idle even if a key has opened the throttle since.
  double const middle{pad.pulled() > 0 ? idle + pad.pulled() : at};
  menu_place const knob{track.left + 3, middle - places.knob / 2, track.width - 6, places.knob};
  canvas.box(knob, places.knob * 0.4, pad.braking() ? amber(1.0) : grey(1.0, pad.throttle_held() ? 1.0 : 0.88), 0, 0);
  auto const percent{std::lround((static_cast<double>(std::max(engine.throttle, idle_throttle)) - idle_throttle) * 100 / (full_throttle - idle_throttle))};
  canvas.words(pad.braking() ? "BRAKE" : percent == 0 ? "IDLE" : std::format("{}%", percent), {knob.left + 3, knob.top, knob.width - 6, knob.height}, 15, 9, ink);
}

void draw_rudder(ios::pad const &pad, pad_canvas &canvas) {
  auto const &at{pad.flying()->rudder};
  double const side{at.height};
  canvas.box(at, side / 2, shade, edge, 1.5);
  double const middle{at.top + side / 2};
  // An arrow at each end.
  for(double const way : {-1.0, 1.0}) {
    double const x{way < 0 ? at.left + side * 0.4 : at.left + at.width - side * 0.4};
    using enum outline_step::kind;
    std::array<outline_step, 3> const arrow{{
      {move, {{x - way * 4, middle - 7}}},
      {line, {{x + way * 4, middle}}},
      {line, {{x - way * 4, middle + 7}}},
    }};
    canvas.shape(arrow, grey(1.0, 1.0), 3);
  }
  double const width{side * 1.25};
  double const reach{std::max((at.width - width) / 2 - 4, 0.0)};
  menu_place const knob{at.left + at.width / 2 + pad.steered() * reach - width / 2, at.top + 4, width, side - 8};
  canvas.box(knob, knob.height / 2, grey(1.0, pad.rudder_held() ? 1.0 : 0.88), 0, 0);
  canvas.words("RUDDER", {knob.left + 5, knob.top, knob.width - 10, knob.height}, 11, 6, ink);
}

void draw_round(ios::pad const &pad, ios::pad_key const &key, ios::round_button const &button, pad_canvas &canvas) {
  auto const &at{key.frame};
  double const side{at.width};
  bool const guns{button.drawing == weapon_drawing::guns};
  auto const ready{pad.ready(key.id.control)};
  double const strength{ready && *ready == 0 ? 0.4 : 1.0};
  auto of{[strength](argb const colour){return faded(colour, strength);}};
  argb const ground{pad.holding(key.id) ? grey(0.9, 0.6) : guns ? coloured(0.8, 0.1, 0.15, 0.6) : shade};
  canvas.box(at, side / 2, of(ground), of(edge), guns ? 2.5 : 1.5);
  // The drawing, from the button's sides to points; a circle's second point is its radius.
  auto steps{ios::weapon_outline(button.drawing)};
  double const x{at.left + side * ios::outline_middle.x};
  double const y{at.top + side * ios::outline_middle.y};
  for(auto &[what, points] : steps) {
    double const radius{points[1].x * side};
    for(auto &point : points) point = {x + point.x * side, y + point.y * side};
    if(what == outline_step::kind::circle) points[1] = {radius, 0};
  }
  canvas.shape(steps, of(grey(1.0, 1.0)), guns ? side * 0.03 : 0);
  double const size{std::max(9.0, side * (guns ? 0.13 : 0.15))};
  canvas.words(button.label, {at.left + side * 0.14, at.top + side * 0.66, side * 0.72, side * 0.2}, size, size * 0.6, of(grey(1.0, 1.0)));
  if(!ready || button.drawing == weapon_drawing::charge) return;               // The one charge there is, or none, needs no number.
  // At the left, clear of the next weapon: at the top, but for the guns, whose top left is the cannon's.
  double const badge{std::max(22.0, side * (guns ? 0.24 : 0.3))};
  menu_place const count{at.left - badge * 0.15, guns ? at.top + side - badge * 0.85 : at.top - badge * 0.15, badge, badge};
  canvas.box(count, badge / 2, of(amber(1.0)), of(grey(0.0, 1.0)), 1.5);
  canvas.words(std::to_string(*ready), {count.left + 2, count.top, badge - 4, badge}, 12, 7, of(grey(0.0, 1.0)));
}

void draw_stick(ios::pad const &pad, pad_canvas &canvas) {
  // The ring is about where the thumb landed, and the knob as far from there as it was moved.
  auto const &rest{pad.walking()->stick};
  double const side{rest.width};
  auto const held{pad.walked_by().centre()};
  auto const middle{held.value_or(ios::thumb_stick::offset{rest.left + side / 2, rest.top + side / 2})};
  canvas.box({middle.x - side / 2, middle.y - side / 2, side, side}, side / 2, shade, edge, 1.5);
  // An arrow each way.
  double const out{side * 0.38};
  for(auto const &[x, y] : std::array<ios::thumb_stick::offset, 4>{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}}) {
    auto at{[&](double const along, double const aside){return outline_step::point{middle.x + x * along - y * aside, middle.y + y * along + x * aside};}};
    using enum outline_step::kind;
    std::array<outline_step, 3> const arrow{{{move, {at(out - 3.5, -7)}}, {line, {at(out + 3.5, 0)}}, {line, {at(out - 3.5, 7)}}}};
    canvas.shape(arrow, grey(1.0, 1.0), 3);
  }
  auto const moved{pad.walked_by().knob()};
  double const knob{side * 0.42};
  canvas.box({middle.x + moved.x - knob / 2, middle.y + moved.y - knob / 2, knob, knob}, knob / 2, grey(1.0, held ? 1.0 : 0.88), 0, 0);
}

void draw_hint(ios::pad const &pad, pad_canvas &canvas) {
  auto const &at{pad.walking()->hint};
  canvas.box(at, at.height / 2, shade, 0, 0);
  canvas.words(std::string{pad.hinted()}, {at.left + at.height / 2, at.top, at.width - at.height, at.height}, at.height * 0.5, at.height * 0.3, grey(1.0, 1.0));
}

} // anonymous namespace

pad_drawing::showing pad_drawing::now(ios::pad const &pad) {
  showing now{
    .throttle{pad.engine().throttle},
    .most{pad.engine().most},
    .pulled{pad.pulled()},
    .steered{pad.steered()},
    .braking{pad.braking()},
    .throttle_held{pad.throttle_held()},
    .rudder_held{pad.rudder_held()},
    .stick{pad.walked_by().centre()},
    .knob{pad.walked_by().knob()},
    .hint{pad.hinted()},
  };
  for(std::size_t index{0}; index < ios::round_buttons.size(); ++index) {
    now.held[index] = pad.holding({ios::pad_button::control, ios::round_buttons[index].id});
    now.ready[index] = pad.ready(ios::round_buttons[index].id);
  }
  return now;
}

bool pad_drawing::changed(ios::pad &pad) {
  bool const buttons{pad.take_dirty()};
  auto const shows{now(pad)};
  return std::exchange(last, shows) != shows || buttons;
}

void pad_drawing::draw(ios::pad const &pad, pad_canvas &canvas) {
  if(pad.tray()) canvas.box(*pad.tray(), 12, grey(0.0, 0.45), 0, 0);
  // A round button has no label, and is drawn as itself, over the rest.
  for(auto const &key : pad.keys()) {
    if(!key.label.empty()) draw_key(key, pad.holding(key.id), canvas);
  }
  if(pad.throttle_shown()) draw_throttle(pad, canvas);
  if(pad.rudder_shown()) draw_rudder(pad, canvas);
  for(auto const &button : ios::round_buttons) {
    for(auto const &key : pad.keys()) {
      if(key.label.empty() && key.id.control == button.id) draw_round(pad, key, button, canvas);
    }
  }
  if(pad.stick_shown()) draw_stick(pad, canvas);
  if(!pad.hinted().empty()) draw_hint(pad, canvas);
}

} // namespace corncob::android
