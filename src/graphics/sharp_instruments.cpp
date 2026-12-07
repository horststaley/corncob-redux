#include "sharp_instruments.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace corncob::graphics {

namespace {

using polyline = std::vector<panel_point>;

colour_index constexpr black{0};
colour_index constexpr grey{7};
double constexpr needle_width{0.5};                                            // Half of the panel's one-pixel lines.
double constexpr mark_width{0.45};                                             // Dial marks and lettering, a little finer.

panel_point on_ellipse(panel_point const &centre, panel_point const &radii, double const degrees) noexcept {
  /// Clockwise from straight up, as the needles turn
  double const radians{degrees * std::numbers::pi / 180.0};
  return {centre.x + std::sin(radians) * radii.x, centre.y - std::cos(radians) * radii.y};
}

std::vector<polyline> glyph(char const letter) {
  /// Stroke lettering drawn for these dials, on a grid 6 units high whose width glyph_width gives
  switch(letter) {
  case '0': return {{{1, 0}, {2, 0}, {3, 1}, {3, 5}, {2, 6}, {1, 6}, {0, 5}, {0, 1}, {1, 0}}};
  case '1': return {{{0.5, 1}, {1.5, 0}, {1.5, 6}}};
  case '2': return {{{0, 1}, {1, 0}, {2, 0}, {3, 1}, {3, 2}, {0, 6}, {3, 6}}};
  case '3': return {{{0, 1}, {1, 0}, {2, 0}, {3, 1}, {3, 2}, {2, 3}, {1, 3}}, {{2, 3}, {3, 4}, {3, 5}, {2, 6}, {1, 6}, {0, 5}}};
  case '4': return {{{2.5, 6}, {2.5, 0}, {0, 4}, {3, 4}}};
  case '5': return {{{3, 0}, {0, 0}, {0, 2.5}, {2, 2.5}, {3, 3.5}, {3, 5}, {2, 6}, {1, 6}, {0, 5}}};
  case '6': return {{{3, 1}, {2, 0}, {1, 0}, {0, 1}, {0, 5}, {1, 6}, {2, 6}, {3, 5}, {3, 4}, {2, 3}, {1, 3}, {0, 4}}};
  case '7': return {{{0, 0}, {3, 0}, {3, 1}, {1, 6}}};
  case '8': return {{{1, 0}, {2, 0}, {3, 1}, {3, 2}, {2, 3}, {1, 3}, {0, 2}, {0, 1}, {1, 0}}, {{1, 3}, {2, 3}, {3, 4}, {3, 5}, {2, 6}, {1, 6}, {0, 5}, {0, 4}, {1, 3}}};
  case '9': return {{{0, 5}, {1, 6}, {2, 6}, {3, 5}, {3, 1}, {2, 0}, {1, 0}, {0, 1}, {0, 2}, {1, 3}, {2, 3}, {3, 2}}};
  case 'C': return {{{4, 1}, {3, 0}, {1, 0}, {0, 1}, {0, 5}, {1, 6}, {3, 6}, {4, 5}}};
  case 'H': return {{{0, 0}, {0, 6}}, {{4, 0}, {4, 6}}, {{0, 3}, {4, 3}}};
  case 'N': return {{{0, 6}, {0, 0}, {4, 6}, {4, 0}}};
  case 'E': return {{{3, 0}, {0, 0}, {0, 6}, {3, 6}}, {{0, 3}, {2, 3}}};
  case 'S': return {{{3, 1}, {2, 0}, {1, 0}, {0, 1}, {0, 2}, {1, 3}, {2, 3}, {3, 4}, {3, 5}, {2, 6}, {1, 6}, {0, 5}}};
  case 'W': return {{{0, 0}, {1.5, 6}, {3, 2}, {4.5, 6}, {6, 0}}};
  default: return {};
  }
}

double glyph_width(char const letter) noexcept {
  /// The span of a glyph's strokes, which with the line's own width is the panel's lettering width
  switch(letter) {
  case 'C':
  case 'H':
  case 'N':
    return 4;
  case 'W':
    return 6;
  default:
    return 3;
  }
}

double length(double const x, double const y) noexcept {
  /// std::hypot guards against overflow these small distances never reach, at several times the cost
  return std::sqrt(x * x + y * y);
}

double distance(sharp_instruments::shape const &item, panel_point const &point) noexcept {
  /// Signed distance from the shape's edge in panel pixels, negative inside; near enough at an ellipse's edge
  double const x{point.x - item.a.x};
  double const y{point.y - item.a.y};
  switch(item.kind) {
  case sharp_instruments::shape::form::box:
    {
    double const qx{std::abs(x) - item.b.x + item.width};
    double const qy{std::abs(y) - item.b.y + item.width};
    return length(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - item.width;
  }
  case sharp_instruments::shape::form::ellipse:
  case sharp_instruments::shape::form::ring:
    {
    double const k0{length(x / item.b.x, y / item.b.y)};
    double const k1{length(x / (item.b.x * item.b.x), y / (item.b.y * item.b.y))};
    double const edge{k1 > 0 ? k0 * (k0 - 1) / k1 : -std::min(item.b.x, item.b.y)};
    return item.kind == sharp_instruments::shape::form::ring ? std::abs(edge) - item.width : edge;
  }
  case sharp_instruments::shape::form::segment:
    {
    double const dx{item.b.x - item.a.x};
    double const dy{item.b.y - item.a.y};
    double const squared{dx * dx + dy * dy};
    double const along{squared > 0 ? std::clamp((x * dx + y * dy) / squared, 0.0, 1.0) : 0.0};
    return length(x - along * dx, y - along * dy) - item.width;
  }
  }
  return 1.0;
}

// The shares of the panel's colours that make up a frame pixel; a pixel's few shapes mix only a few colours.
class colour_mix {
private:
  std::array<colour_index, 16> indices{};
  std::array<float, 16> shares{};
  unsigned int count{0};

  void add(colour_index const index, float const share) noexcept {
    for(unsigned int i{0}; i != count; ++i) {
      if(indices[i] == index) {
        shares[i] += share;
        return;
      }
    }
    indices[count] = index;
    shares[count++] = share;
  }

public:
  explicit colour_mix(colour_index const index) noexcept {
    add(index, 1);
  }
  colour_mix(colour_index const index, sharp_instruments::dial_pixel const &dial) noexcept {
    add(index, dial.panel);
    add(black, dial.black);
    add(grey, dial.grey);
  }
  void replace(colour_index const colour, float const cover) noexcept {
    if(cover >= 1) count = 0;
    for(unsigned int i{0}; i != count; ++i) shares[i] *= 1 - cover;
    add(static_cast<colour_index>(colour & 15u), cover);
  }
  void high_plane(float const cover) noexcept {
    /// The panel's high-plane lines add 8 to the colour under them, as INST's needles do
    colour_mix const before{*this};
    count = 0;
    for(unsigned int i{0}; i != before.count; ++i) {
      auto const index{before.indices[i]};
      if(index >= 8) {
        add(index, before.shares[i]);
        continue;
      }
      if(cover < 1) add(index, before.shares[i] * (1 - cover));
      add(static_cast<colour_index>(index | 8u), before.shares[i] * cover);
    }
  }
  render::rgba_pixel shown(auto const &colour) const noexcept {
    float red{0};
    float green{0};
    float blue{0};
    for(unsigned int i{0}; i != count; ++i) {
      auto const value{colour(indices[i])};
      red += shares[i] * value.red;
      green += shares[i] * value.green;
      blue += shares[i] * value.blue;
    }
    auto channel{[](float const value){return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 255.0f)));}};
    return {.red{channel(red)}, .green{channel(green)}, .blue{channel(blue)}};
  }
};

} // anonymous namespace

sharp_instruments::shape sharp_instruments::placed(shape value) const noexcept {
  /// Record the frame pixels the shape can reach, a pixel beyond its edge for the blend
  double low_x{value.a.x};
  double low_y{value.a.y};
  double high_x{value.a.x};
  double high_y{value.a.y};
  switch(value.kind) {
  case shape::form::box:
  case shape::form::ellipse:
    low_x -= value.b.x;
    low_y -= value.b.y;
    high_x += value.b.x;
    high_y += value.b.y;
    break;
  case shape::form::ring:
    low_x -= value.b.x + value.width;
    low_y -= value.b.y + value.width;
    high_x += value.b.x + value.width;
    high_y += value.b.y + value.width;
    break;
  case shape::form::segment:
    low_x = std::min(value.a.x, value.b.x) - value.width;
    low_y = std::min(value.a.y, value.b.y) - value.width;
    high_x = std::max(value.a.x, value.b.x) + value.width;
    high_y = std::max(value.a.y, value.b.y) + value.width;
    break;
  }
  value.left = static_cast<int>(std::floor(placement.left + low_x * placement.scale)) - 1;
  value.top = static_cast<int>(std::floor(placement.top + low_y * placement.scale)) - 1;
  value.right = static_cast<int>(std::ceil(placement.left + high_x * placement.scale)) + 1;
  value.bottom = static_cast<int>(std::ceil(placement.top + high_y * placement.scale)) + 1;
  return value;
}

sharp_instruments::sharp_instruments(panel_placement const &placement, unsigned int const width, unsigned int const height) :
  placement{placement},
  width{static_cast<int>(width)},
  height{static_cast<int>(height)} {
  /// The panel's dials, redrawn in its own colours and places, then painted once into the frame pixels they reach
  std::vector<shape> *into{&dial_shapes};
  auto add{[this, &into](shape const &value){into->push_back(placed(value));}};
  columns.resize(width);
  for(unsigned int x{0}; x != width; ++x) columns[x] = static_cast<int>(std::floor((x - placement.left) / placement.scale));
  auto box{[&](double const left, double const top, double const right, double const bottom, double const corner, colour_index const colour){
    add({shape::form::box, {(left + right) * 0.5, (top + bottom) * 0.5}, {(right - left) * 0.5, (bottom - top) * 0.5}, corner, pixel_operation::replace, colour});
  }};
  auto ellipse{[&](panel_point const &centre, panel_point const &radii, colour_index const colour){
    add({shape::form::ellipse, centre, radii, 0, pixel_operation::replace, colour});
  }};
  auto ring{[&](panel_point const &centre, panel_point const &radii, double const width){
    add({shape::form::ring, centre, radii, width, pixel_operation::replace, grey});
  }};
  auto line{[&](panel_point const &start, panel_point const &end, double const width){
    add({shape::form::segment, start, end, width, pixel_operation::replace, grey});
  }};
  auto stroke{[&](polyline const &points, double const width){
    for(size_t i{1}; i < points.size(); ++i) line(points[i - 1], points[i], width);
  }};
  // Lettering centred where the panel letters each dial.
  auto letter{[&](char const value, panel_point const &centre){
    double const left{centre.x - glyph_width(value) * 0.5};
    double const top{centre.y - 3};
    for(auto const &points : glyph(value)) {
      polyline placed;
      for(auto const &point : points) placed.push_back({left + point.x, top + point.y});
      stroke(placed, mark_width);
    }
  }};
  auto arc{[&](panel_point const &centre, panel_point const &radii, double const from, double const to){
    polyline points;
    unsigned int constexpr steps{32};
    for(unsigned int i{0}; i <= steps; ++i) points.push_back(on_ellipse(centre, radii, from + (to - from) * i / steps));
    stroke(points, mark_width);
    return points;
  }};
  auto tick{[&](panel_point const &centre, panel_point const &radii, double const degrees, double const inner, double const outer){
    line(on_ellipse(centre, {radii.x * inner, radii.y * inner}, degrees), on_ellipse(centre, {radii.x * outer, radii.y * outer}, degrees), mark_width);
  }};

  // Engine temperature: cold to hot under an arrowed arc.
  box(10, 210, 53, 240, 0, grey);
  box(13, 213, 50, 237, 5, black);
  auto const scale_arc{arc({32.5, 229.5}, {15.5, 14.5}, -65, 65)};
  for(auto const &[end, before] : {std::pair{scale_arc.front(), scale_arc[1]}, std::pair{scale_arc.back(), scale_arc[scale_arc.size() - 2]}}) {
    double const dx{end.x - before.x};
    double const dy{end.y - before.y};
    double const length{std::hypot(dx, dy)};
    panel_point const along{dx / length, dy / length};
    for(double const side : {-1.0, 1.0}) {
      line(end, {end.x - along.x * 1.8 + along.y * side * 1.3, end.y - along.y * 1.8 - along.x * side * 1.3}, mark_width);
    }
  }
  letter('C', {20, 231.5});
  letter('H', {42, 231.5});
  // Oil pressure: a ringed dial on the panel's own stippled ground.
  ellipse({80, 225}, {18, 13.5}, black);
  ring({80, 225}, {16.5, 12.5}, mark_width);
  for(double const degrees : {-135, -90, -45, 0, 45, 90, 135}) tick({79.5, 224.5}, {16.5, 12.5}, degrees, 0.62, 0.86);
  ellipse({79.5, 224.5}, {1.2, 1.2}, grey);
  // Compass.
  box(106, 210, 149, 240, 0, grey);
  ellipse({127.5, 225}, {19.5, 13}, black);
  letter('N', {128, 216.5});
  letter('W', {113.5, 224.5});
  letter('E', {142.5, 224.5});
  letter('S', {128.5, 233.5});
  // Pitch, inside the panel's striped surround.
  ellipse({175.5, 225.5}, {21.5, 14.5}, black);
  ring({175.5, 225.5}, {22, 15}, 0.6);
  // Altimeter: one turn of the long hand is a tenth of a turn of the next.
  box(10, 243, 77, 291, 0, grey);
  ellipse({43.5, 267}, {28.5, 20}, black);
  std::array<panel_point, 10> constexpr altitude_numerals{{
    {43, 251.5}, {55.5, 254.5}, {65, 259.5}, {65, 272.5}, {55.5, 278.5}, {44, 282.5}, {31, 278.5}, {22, 272.5}, {22, 259.5}, {32, 253.5},
  }};
  for(unsigned int i{0}; i != altitude_numerals.size(); ++i) {
    // The 1 and 2 light up at ten and twenty thousand feet, so they are drawn each frame instead.
    into = i == 1 || i == 2 ? &lit_numerals[i - 1] : &dial_shapes;
    letter(static_cast<char>('0' + i), altitude_numerals[i]);
  }
  into = &dial_shapes;
  // Airspeed.
  box(82, 243, 149, 291, 0, grey);
  ellipse({115.5, 267}, {28.5, 20}, black);
  std::array<panel_point, 5> constexpr airspeed_numerals{{{115, 251.5}, {137.5, 261.5}, {128, 279.5}, {102, 279.5}, {93.5, 261.5}}};
  for(unsigned int i{0}; i != airspeed_numerals.size(); ++i) letter(static_cast<char>('0' + i), airspeed_numerals[i]);
  // Climb: the needle's sweep, from falling at the lower right round to climbing at the upper right, level at the left.
  box(10, 294, 77, 342, 0, grey);
  ellipse({43.5, 318}, {28.5, 20}, black);
  panel_point constexpr climb_centre{43.5, 318.5};
  panel_point constexpr climb_radii{23, 16};
  arc(climb_centre, climb_radii, 150, 390);
  for(double const degrees : {150, 210, 330, 390}) tick(climb_centre, climb_radii, degrees, 1, 1.18);
  tick(climb_centre, climb_radii, 270, 0.9, 1.26);
  // Artificial horizon, around the aircraft's ring.
  box(83, 294, 150, 342, 0, grey);
  box(87, 297, 146, 339, 6, black);
  ring({116.5, 318.5}, {6, 4}, mark_width);

  left = this->width;
  top = this->height;
  for(auto const &item : dial_shapes) {
    left = std::min(left, std::max(item.left, 0));
    top = std::min(top, std::max(item.top, 0));
    right = std::max(right, std::min(item.right, this->width));
    bottom = std::max(bottom, std::min(item.bottom, this->height));
  }
  if(left >= right || top >= bottom) {
    left = top = right = bottom = 0;
    return;
  }
  dial_pixels.assign(static_cast<size_t>(right - left) * static_cast<size_t>(bottom - top), {1, 0, 0});
  std::vector<shape const *> row_shapes;
  for(int y{top}; y != bottom; ++y) {
    row_shapes.clear();
    for(auto const &item : dial_shapes) {
      if(y >= item.top && y < item.bottom) row_shapes.push_back(&item);
    }
    double const panel_y{(y + 0.5 - placement.top) / placement.scale};
    for(int x{left}; x != right; ++x) {
      auto &pixel{dial_pixels[static_cast<size_t>(y - top) * static_cast<size_t>(right - left) + static_cast<size_t>(x - left)]};
      panel_point const point{(x + 0.5 - placement.left) / placement.scale, panel_y};
      for(auto const *item : row_shapes) {
        if(x < item->left || x >= item->right) continue;
        auto const cover{static_cast<float>(std::clamp(0.5 - distance(*item, point) * placement.scale, 0.0, 1.0))};
        if(cover <= 0) continue;
        pixel.panel *= 1 - cover;
        pixel.black *= 1 - cover;
        pixel.grey *= 1 - cover;
        (item->colour == black ? pixel.black : pixel.grey) += cover;
      }
    }
  }
}

bool sharp_instruments::fits(panel_placement const &where, unsigned int const frame_width, unsigned int const frame_height) const noexcept {
  /// Whether the painted dials suit a frame of this size with the panel placed there
  return where.left == placement.left && where.top == placement.top && where.scale == placement.scale && static_cast<int>(frame_width) == width
    && static_cast<int>(frame_height) == height;
}

std::span<sharp_instruments::shape const> sharp_instruments::dials() const noexcept {
  return dial_shapes;
}

std::vector<sharp_instruments::shape> sharp_instruments::marks(std::span<instrument_mark const> const marks, instrument_readings const &readings) const {
  /// The altimeter's lit numerals, then the needles and marks through the middles of the pixels the panel would draw them on
  std::vector<shape> result;
  result.reserve(marks.size() + lit_numerals[0].size() + lit_numerals[1].size());
  for(auto const &[numeral, lit] : {std::pair{&lit_numerals[0], readings.ten_thousand_feet}, std::pair{&lit_numerals[1], readings.twenty_thousand_feet}}) {
    for(auto stroke : *numeral) {
      stroke.colour = lit ? lit_lettering : grey;
      result.push_back(stroke);
    }
  }
  for(auto const &mark : marks) {
    panel_point const start{mark.start.x + 0.5, mark.start.y + 0.5};
    if(mark.shape == instrument_mark::form::knob) {
      // The disc covers five pixels across and four down, centred between its middle two rows.
      result.push_back(placed({shape::form::ellipse, {start.x, mark.start.y}, {2.5, 2}, 0, mark.operation, mark.colour}));
    } else {
      result.push_back(placed({shape::form::segment, start, {mark.end.x + 0.5, mark.end.y + 0.5}, needle_width, mark.operation, mark.colour}));
    }
  }
  return result;
}

void sharp_instruments::draw(render::framebuffer &output, indexed_framebuffer const &panel, std::array<render::rgba_pixel, 16> const &palette,
                             bool const monochrome, std::span<shape const> const marks, int const first_row, int const last_row) const {
  /// Each pixel starts as the panel's colour under it with the painted dials over it, then each mark moves its share of the
  /// colour as the panel's lines would
  auto shown{[&](unsigned int const index){
    return monochrome ? (index != 0 ? render::rgba_pixel{255, 255, 255} : render::rgba_pixel{0, 0, 0}) : palette[index];
  }};
  std::vector<shape const *> row_marks;
  std::vector<shape const *> nearby;
  std::vector<std::pair<int, int>> spans;
  for(int y{std::max(first_row, 0)}; y < std::min(last_row, height); ++y) {
    int const py{static_cast<int>(std::floor((y - placement.top) / placement.scale))};
    if(py < 0 || py >= static_cast<int>(panel.height)) continue;
    row_marks.clear();
    spans.clear();
    bool const dial_row{y >= top && y < bottom};
    if(dial_row) spans.emplace_back(left, right);
    for(auto const &item : marks) {
      if(y < item.top || y >= item.bottom) continue;
      row_marks.push_back(&item);
      spans.emplace_back(std::max(item.left, 0), std::min(item.right, width));
    }
    if(spans.empty()) continue;
    std::ranges::sort(spans);
    double const panel_y{(y + 0.5 - placement.top) / placement.scale};
    auto *const row{output.pixels.data() + static_cast<size_t>(y) * output.width};
    int done{0};
    int run_end{0};
    for(auto const &[first, last] : spans) {
      for(int x{std::max(first, done)}; x < last; ++x) {
        // The row's marks that reach the next few columns, in drawing order.
        if(x >= run_end) {
          int constexpr run{16};
          run_end = x + run;
          nearby.clear();
          for(auto const *item : row_marks) {
            if(item->left < run_end && item->right > x) nearby.push_back(item);
          }
        }
        int const px{columns[static_cast<size_t>(x)]};
        if(px < 0 || px >= static_cast<int>(panel.width)) continue;
        auto const base{static_cast<colour_index>(panel.pixels[static_cast<unsigned int>(py) * panel.width + static_cast<unsigned int>(px)] & 15u)};
        bool const dial{dial_row && x >= left && x < right};
        auto const *const painted{dial ? &dial_pixels[static_cast<size_t>(y - top) * static_cast<size_t>(right - left) + static_cast<size_t>(x - left)] : nullptr};
        if(nearby.empty()) {
          // Away from the marks, a pixel the dials leave alone already shows the panel, and one they paint solid needs no mixing,
          // nor drawing if the panel under it has that colour.
          if(!painted || painted->panel == 1) continue;
          if(painted->panel == 0 && (painted->black == 1 || painted->grey == 1)) {
            colour_index const solid{painted->black == 1 ? black : grey};
            if(solid != base) row[x] = shown(solid);
            continue;
          }
        }
        colour_mix mix{painted ? colour_mix{base, *painted} : colour_mix{base}};
        panel_point const point{(x + 0.5 - placement.left) / placement.scale, panel_y};
        for(auto const *item : nearby) {
          if(x < item->left || x >= item->right) continue;
          auto const cover{static_cast<float>(std::clamp(0.5 - distance(*item, point) * placement.scale, 0.0, 1.0))};
          if(cover <= 0) continue;
          if(item->operation == pixel_operation::high_plane) {
            mix.high_plane(cover);
          } else {
            mix.replace(item->colour, cover);
          }
        }
        row[x] = mix.shown(shown);
      }
      done = std::max(done, last);
    }
  }
}

} // namespace corncob::graphics
