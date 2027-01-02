#include "chase_hud.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include "flight/landing.h"
#include "graphics/stroke_lettering.h"

namespace corncob::graphics {

namespace {

// The HUD is laid out in units, hud_scale of the original display's pixels as the view shows them, of which it has 350
// down it, or 640 across it if that is fewer, as the gunsight is scaled.
double constexpr line_width{0.9};                                              // A stroke's width, though never under a frame pixel.
double constexpr edge_width{0.8};                                              // How far the dark edge reaches beyond a stroke.
double constexpr letter_height{9};
double constexpr letter_gap{1.5};                                              // Between glyphs, in the lettering's own grid units.
double constexpr readout_reach{125};                                           // From the view's middle out to the tips of the airspeed and altitude boxes.
double constexpr readout_tip{5};                                               // The length of a box's point.
double constexpr readout_padding{3};                                           // Between a box and its lettering.
double constexpr sight_gap{6};                                                 // From the sight's middle to where each of its four arms starts,
double constexpr sight_reach{14};
// The mirror is measured in the original display's own pixels as the view shows them, whatever the HUD's size: its
// height, the cockpit's rear view being 91, and the gap under it.
double constexpr mirror_height{72};
double constexpr mirror_margin{6};                                              // and to where it ends.

// A string's width in the lettering's grid units.
double lettering_width(std::string_view const text) noexcept {
  double width{0};
  for(char const letter : text) width += stroke_glyph_width(letter) + letter_gap;
  return text.empty() ? 0 : width - letter_gap;
}

// A whole number with its thousands grouped.
std::string grouped(unsigned int const value) {
  auto text{std::to_string(value)};
  for(auto place{static_cast<ptrdiff_t>(text.size()) - 3}; place > 0; place -= 3) text.insert(static_cast<size_t>(place), 1, ',');
  return text;
}

} // anonymous namespace

hud_readings read_hud(flight::aircraft_state const &aircraft) noexcept {
  /// The airspeed and height INST turns its needles by, as numbers: the airspeed dial's five numerals span 19,648 of the
  /// forward airflow's units, which the manual counts in hundreds of miles an hour, and the altimeter's long hand turns
  /// once in 3050 of height's, a hundred feet
  int const airflow{std::max(0, static_cast<int>(aircraft.body_velocity.x)) * (aircraft.variant == flight::aircraft_variant::experimental ? 4 : 1)};
  int32_t const height{std::max(0, aircraft.position.z - flight::landing_state::aircraft_height)};
  return {
    .airspeed{airflow * 500.0 / 19'648},
    .altitude{height * 100.0 / 3050},
  };
}

clip_rectangle hud_mirror_bounds(clip_rectangle const &view) noexcept {
  /// Whole pixels, so that the mirror's picture is drawn at exactly its size
  double const pixel{std::min((view.right - view.left) / 640.0, (view.bottom - view.top) / 350.0)};
  int const width{(view.right - view.left) / 2};
  int const height{static_cast<int>(std::lround(mirror_height * pixel))};
  int const left{view.left + (view.right - view.left - width) / 2};
  int const bottom{view.bottom - static_cast<int>(std::lround(mirror_margin * pixel))};
  return {left, bottom - height, left + width, bottom};
}

hud_drawing lay_out_hud(hud_readings const &readings, clip_rectangle const &view, std::optional<panel_point> const &sight, double const sight_size,
                        bool const mirror) {
  /// Everything is placed from the view's middle, in the HUD's units, and its fixed lines through the middles of pixels
  double const unit{hud_scale * std::min((view.right - view.left) / 640.0, (view.bottom - view.top) / 350.0)};
  double const centre_x{(view.left + view.right) * 0.5};
  double const centre_y{(view.top + view.bottom) * 0.5};
  hud_drawing drawing{
    .strokes{},
    .half_width{std::max(line_width * unit, 1.0) * 0.5},
    .edge{std::max(edge_width * unit, 1.0)},
  };
  auto snapped{[](double const value){return std::floor(value) + 0.5;}};
  auto across{[&](double const x){return snapped(centre_x + x * unit);}};
  auto down{[&](double const y){return snapped(centre_y + y * unit);}};
  auto line{[&](panel_point const &from, panel_point const &to){drawing.strokes.push_back({from, to});}};
  // Lettering with its right end and its middle height at a place in the frame.
  double const grid{letter_height / 6 * unit};
  auto letter{[&](std::string_view const text, double const right, double const middle){
    double left{right - lettering_width(text) * grid};
    double const top{middle - 3 * grid};
    for(char const each : text) {
      for(auto const &stroke : stroke_glyph(each)) {
        for(size_t i{1}; i < stroke.size(); ++i) {
          line({left + stroke[i - 1].x * grid, top + stroke[i - 1].y * grid}, {left + stroke[i].x * grid, top + stroke[i].y * grid});
        }
      }
      left += (stroke_glyph_width(each) + letter_gap) * grid;
    }
  }};
  // A boxed number beside the view's middle, the box pointed towards it: to the left of it, pointing right, or to the
  // right of it. The box is as wide as the widest number it shows, and the number's last digit stays in place.
  auto readout{[&](std::string_view const text, std::string_view const widest, bool const left_side){
    double const side{left_side ? -1.0 : 1.0};
    double const half_height{letter_height * 0.5 + readout_padding};
    double const width{lettering_width(widest) * letter_height / 6 + readout_padding * 2};
    double const tip{across(side * readout_reach)};
    double const inner{across(side * (readout_reach + readout_tip))};
    double const outer{across(side * (readout_reach + readout_tip + width))};
    double const top{down(-half_height)};
    double const bottom{down(half_height)};
    // The point and the lettering keep to the box's own middle, wherever its lines fell among the pixels.
    double const middle{(top + bottom) * 0.5};
    line({inner, top}, {outer, top});
    line({outer, top}, {outer, bottom});
    line({outer, bottom}, {inner, bottom});
    line({inner, bottom}, {tip, middle});
    line({tip, middle}, {inner, top});
    letter(text, std::max(inner, outer) - readout_padding * unit, middle);
  }};
  // Airspeed to the left, in miles an hour; the experimental aircraft's takes four digits.
  readout(std::to_string(static_cast<unsigned int>(std::lround(std::clamp(readings.airspeed, 0.0, 9999.0)))), "8888", true);
  // Altitude to the right, in feet to the nearest ten, which is as finely as it can be read while it changes.
  readout(grouped(static_cast<unsigned int>(std::lround(std::clamp(readings.altitude, 0.0, 99'990.0) / 10)) * 10), "88,888", false);
  // The mirror's frame runs through the pixels just outside its picture.
  std::optional<clip_rectangle> glass;
  if(mirror) {
    glass = hud_mirror_bounds(view);
    double const left{glass->left - 0.5};
    double const top{glass->top - 0.5};
    double const right{glass->right + 0.5};
    double const bottom{glass->bottom + 0.5};
    line({left, top}, {right, top});
    line({right, top}, {right, bottom});
    line({right, bottom}, {left, bottom});
    line({left, bottom}, {left, top});
  }
  // The sight: a cross open at its middle, on the pixel where the rounds go, so that its arms stay sharp wherever that is.
  // Over the mirror, in a steep dive, it would mark nothing the mirror shows, and is left out.
  double const to{sight_reach * sight_size * unit};
  if(sight && !(glass && sight->x >= glass->left - to && sight->x < glass->right + to && sight->y >= glass->top - to && sight->y < glass->bottom + to)) {
    panel_point const middle{snapped(sight->x), snapped(sight->y)};
    double const from{sight_gap * sight_size * unit};
    for(auto const &[x, y] : {std::pair{-1.0, 0.0}, std::pair{1.0, 0.0}, std::pair{0.0, -1.0}, std::pair{0.0, 1.0}}) {
      line({middle.x + x * from, middle.y + y * from}, {middle.x + x * to, middle.y + y * to});
    }
  }
  return drawing;
}

#ifndef N64
hud_drawing lay_out_guide(walking_guide const &guide, clip_rectangle const &view) {
  /// In units of the original display's pixels as the view shows them, as the HUD is, but larger, to be read at a glance
  double constexpr guide_line{2.2};
  double constexpr guide_edge{2.6};
  double constexpr height{13};
  double constexpr arrow{9};                                                   // From its middle to its tip.
  double constexpr gap{10};
  double const unit{std::min((view.right - view.left) / 640.0, (view.bottom - view.top) / 350.0)};
  double const middle{view.top + guide.from_top * (view.bottom - view.top) + guide_depth * unit * 0.5};
  hud_drawing drawing{
    .strokes{},
    .half_width{std::max(guide_line * unit, 1.0) * 0.5},
    .edge{std::max(guide_edge * unit, 1.0)},
    .guides{true},
  };
  double const grid{height / 6 * unit};
  auto const steps{guide.towards ? grouped(guide.towards->steps) + (guide.towards->steps == 1 ? " STEP" : " STEPS") : std::string{}};
  double const beside{guide.towards ? 2 * (gap + arrow) * unit + lettering_width(steps) * grid : 0.0};
  double left{(view.left + view.right - lettering_width(guide.words) * grid - beside) * 0.5};
  auto write{[&](std::string_view const text){
    for(char const each : text) {
      for(auto const &stroke : stroke_glyph(each)) {
        for(size_t i{1}; i < stroke.size(); ++i) {
          drawing.strokes.push_back({{left + stroke[i - 1].x * grid, middle + (stroke[i - 1].y - 3) * grid}, {left + stroke[i].x * grid, middle + (stroke[i].y - 3) * grid}});
        }
      }
      left += (stroke_glyph_width(each) + letter_gap) * grid;
    }
    left -= letter_gap * grid;
  }};
  // The plate's round ends are beyond the words; at its edge it fades within a pixel, which its line has room for.
  panel_point const begins{left, middle};
  drawing.plate_half_width = guide_depth * unit * 0.5 - 1.5;
  write(guide.words);
  drawing.plate = {begins, {left, middle}};
  if(!guide.towards) return drawing;
  panel_point const pivot{left + (gap + arrow) * unit, middle};
  // up is straight ahead, and a bearing to the left turns it to the left
  double const sine{std::sin(guide.towards->bearing)};
  double const cosine{std::cos(guide.towards->bearing)};
  auto turned{[&](double const ahead, double const aside) -> panel_point {
    return {pivot.x - (ahead * sine + aside * cosine) * unit, pivot.y - (ahead * cosine - aside * sine) * unit};
  }};
  auto const tip{turned(arrow, 0)};
  for(auto const &[from, to] : {std::pair{tip, turned(-arrow, 0)}, std::pair{tip, turned(1, arrow * 0.75)}, std::pair{tip, turned(1, -arrow * 0.75)}}) {
    drawing.strokes.push_back({from, to});
  }
  left = pivot.x + (arrow + gap) * unit;
  write(steps);
  drawing.plate->to.x = left;
  return drawing;
}
#endif

#ifndef N64
namespace {

// One clear pixel over another, as one that looks the same over any picture as the two would.
render::rgba_pixel over_plate(render::rgba_pixel const &plate, render::rgba_pixel const &over) noexcept {
  double const upper{over.alpha / 255.0};
  double const lower{plate.alpha / 255.0 * (1 - upper)};
  double const cover{upper + lower};
  auto mixed{[&](uint8_t const top, uint8_t const under){return static_cast<uint8_t>(std::lround((top * upper + under * lower) / cover));}};
  return {
    .red{mixed(over.red, plate.red)},
    .green{mixed(over.green, plate.green)},
    .blue{mixed(over.blue, plate.blue)},
    .alpha{static_cast<uint8_t>(std::lround(cover * 255))},
  };
}

} // anonymous namespace
#endif

void draw_hud(render::framebuffer &target, hud_drawing const &drawing, render::rgba_pixel const &colour, uint8_t const strength, bool const layered,
              int const first_row, int const last_row) {
  /// Each pixel takes its distance from the nearest stroke's edge, and from that how much of it the stroke covers and how
  /// dark the edge beside the stroke is; the two make one pixel that goes over the frame's
  if(drawing.strokes.empty() || strength == 0) return;
#ifndef N64
  if(drawing.plate) {
    hud_drawing const plate{.strokes{*drawing.plate}, .half_width{drawing.plate_half_width}, .edge{1}};
    draw_hud(target, plate, guide_plate, static_cast<uint8_t>(std::lround(guide_plate_cover * strength)), layered, first_row, last_row);
  }
#endif
  int const width{static_cast<int>(target.width)};
  double const reach{drawing.half_width + drawing.edge + 1};
  // The frame's pixels each stroke can reach: columns [left, right) and rows [top, bottom).
  struct extent {
    int left;
    int top;
    int right;
    int bottom;
  };
  std::vector<extent> extents;
  extents.reserve(drawing.strokes.size());
  for(auto const &stroke : drawing.strokes) {
    extents.push_back({
      .left{std::max(static_cast<int>(std::floor(std::min(stroke.from.x, stroke.to.x) - reach)), 0)},
      .top{static_cast<int>(std::floor(std::min(stroke.from.y, stroke.to.y) - reach))},
      .right{std::min(static_cast<int>(std::ceil(std::max(stroke.from.x, stroke.to.x) + reach)), width)},
      .bottom{static_cast<int>(std::ceil(std::max(stroke.from.y, stroke.to.y) + reach))},
    });
  }
  float constexpr nowhere{std::numeric_limits<float>::max()};
  std::vector<float> nearest(target.width, nowhere);
  for(int y{std::max(first_row, 0)}; y < std::min(last_row, static_cast<int>(target.height)); ++y) {
    int first{width};
    int last{0};
    for(size_t i{0}; i != extents.size(); ++i) {
      auto const &span{extents[i]};
      if(y < span.top || y >= span.bottom || span.left >= span.right) continue;
      auto const &stroke{drawing.strokes[i]};
      double const dx{stroke.to.x - stroke.from.x};
      double const dy{stroke.to.y - stroke.from.y};
      double const squared{dx * dx + dy * dy};
      double const py{y + 0.5 - stroke.from.y};
      for(int x{span.left}; x != span.right; ++x) {
        double const px{x + 0.5 - stroke.from.x};
        double const along{squared > 0 ? std::clamp((px * dx + py * dy) / squared, 0.0, 1.0) : 0.0};
        double const off_x{px - along * dx};
        double const off_y{py - along * dy};
        auto const distance{static_cast<float>(std::sqrt(off_x * off_x + off_y * off_y) - drawing.half_width)};
        auto &kept{nearest[static_cast<size_t>(x)]};
        kept = std::min(kept, distance);
      }
      first = std::min(first, span.left);
      last = std::max(last, span.right);
    }
    auto *const row{target.pixels.data() + static_cast<size_t>(y) * target.width};
    for(int x{first}; x < last; ++x) {
      double const distance{std::exchange(nearest[static_cast<size_t>(x)], nowhere)};
      if(distance >= drawing.edge + 0.5) continue;
      // The stroke's edge blends over a pixel; its dark edge is darkest beside it and fades out beyond.
      double const stroke{std::clamp(0.5 - distance, 0.0, 1.0)};
      double const shade{hud_edge_shade * std::clamp(1 - (distance - 0.5) / drawing.edge, 0.0, 1.0)};
      double const cover{stroke + (1 - stroke) * shade};
      auto const alpha{static_cast<uint8_t>(std::lround(cover * strength))};
      if(alpha == 0) continue;
      double const lit{stroke / cover};
      render::rgba_pixel const over{
        .red{static_cast<uint8_t>(std::lround(colour.red * lit))},
        .green{static_cast<uint8_t>(std::lround(colour.green * lit))},
        .blue{static_cast<uint8_t>(std::lround(colour.blue * lit))},
        .alpha{alpha},
      };
      auto &pixel{row[x]};
#ifndef N64
      if(layered && drawing.plate && pixel.alpha != 0 && pixel.alpha != 255) {
        pixel = over_plate(pixel, over);
        continue;
      }
#endif
      if(layered && pixel.alpha != 255) {
        pixel = over;
      } else {
        pixel.red = hud_blend(pixel.red, over.red, alpha);
        pixel.green = hud_blend(pixel.green, over.green, alpha);
        pixel.blue = hud_blend(pixel.blue, over.blue, alpha);
      }
    }
  }
}

} // namespace corncob::graphics
