#include "frame_time_overlay.h"
#include <algorithm>
#include <format>
#include <string>
#include <vector>
#include "graphics/interface.h"

namespace corncob::graphics {

namespace {

render::rgba_pixel constexpr background{0, 0, 0};
render::rgba_pixel constexpr text_colour{255, 255, 85};
render::rgba_pixel constexpr dim{170, 170, 170};
render::rgba_pixel constexpr bar_colour{85, 255, 85};
render::rgba_pixel constexpr slow_bar{255, 85, 85};
unsigned int constexpr columns{48};
unsigned int constexpr text_rows{8};
unsigned int constexpr graph_height{50};                                       // A pixel for each millisecond.

} // anonymous namespace

void frame_time_overlay::add(render::frame_record const &record) {
  second.push_back(record);
  while(record.start - second.front().start > 1.0) second.pop_front();
  graph.push_back(record.total);
  if(graph.size() > graph_frames) graph.pop_front();
  latest = record;
  if(refreshed < 0 || record.start - refreshed >= 0.5) {
    shown = render::summarise(std::vector<render::frame_record>(second.begin(), second.end()), 0);
    refreshed = record.start;
  }
}

void frame_time_overlay::draw(render::framebuffer &frame, std::span<uint8_t const> const font) const {
  auto const picture{image(frame.width, frame.height, font)};
  for(unsigned int y{0}; y != picture.height; ++y) {
    std::copy_n(picture.pixels.begin() + static_cast<ptrdiff_t>(y * picture.width), picture.width, frame.pixels.begin() + static_cast<ptrdiff_t>(y * frame.width));
  }
}

render::framebuffer frame_time_overlay::image(unsigned int const frame_width, unsigned int const frame_height, std::span<uint8_t const> const font) const {
  /// The readout is drawn at a whole multiple of its own pixels: twice them from 1080 rows, four times from 2160
  render::framebuffer picture{.width{0}, .height{0}, .pixels{}};
  if(frame_width == 0 || frame_height == 0) return picture;
  unsigned int const width{columns * 8 + 8};
  unsigned int const height{text_rows * 8 + graph_height + 12};
  render::framebuffer panel;
  interface_canvas canvas{panel, font, 8, width, height};
  canvas.clear(background);
  auto line{[&](unsigned int const row, std::string const &text, render::rgba_pixel const colour){
    canvas.text(4, static_cast<int>(4 + row * 8), text, colour);
  }};
  auto fps{[](double const ms){return ms > 0 ? 1000.0 / ms : 0.0;}};
  line(0, std::format("{} {}x{}  {:.1f} ms  {:.1f} fps", latest.gpu ? "GPU" : "CPU", latest.width, latest.height, shown.mean, fps(shown.mean)), text_colour);
  line(1, std::format("1% low {:.1f} ms  worst {:.1f}  over 33 ms: {}", shown.low_1, shown.worst, shown.over_33), text_colour);
  unsigned int row{2};
  std::string text;
  for(std::size_t part{0}; part != render::frame_part_count; ++part) {
    auto item{std::format("{} {:.1f}", render::frame_part_names[part], shown.parts[part])};
    if(!text.empty() && text.size() + 2 + item.size() > columns) {
      if(row < text_rows) line(row, text, dim);
      ++row;
      text.clear();
    }
    text += (text.empty() ? "" : "  ") + item;
  }
  if(!text.empty() && row < text_rows) line(row, text, dim);
  // The last frames' times, newest on the right, with lines at 1/60 and 1/30 s.
  int const bottom{static_cast<int>(height) - 4};
  for(double const ms : {1000.0 / 60.0, 1000.0 / 30.0}) {
    int const y{bottom - static_cast<int>(ms)};
    canvas.rectangle(4, y, static_cast<int>(width) - 4, y + 1, dim);
  }
  int x{static_cast<int>(width) - 4 - static_cast<int>(graph.size())};
  for(double const total : graph) {
    int const bar{std::clamp(static_cast<int>(total + 0.5), 1, static_cast<int>(graph_height))};
    canvas.rectangle(x, bottom - bar, x + 1, bottom, total > render::frame_summary::stutter ? slow_bar : bar_colour);
    ++x;
  }
  unsigned int const scale{std::max(1u, frame_height / 540)};
  picture.width = std::min(width * scale, frame_width);
  picture.height = std::min(height * scale, frame_height);
  picture.pixels.resize(static_cast<size_t>(picture.width) * picture.height);
  for(unsigned int y{0}; y != picture.height; ++y) {
    for(unsigned int column{0}; column != picture.width; ++column) {
      picture.pixels[y * picture.width + column] = panel.pixels[(y / scale) * width + column / scale];
    }
  }
  return picture;
}

} // namespace corncob::graphics
