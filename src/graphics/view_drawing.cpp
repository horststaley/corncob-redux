#include "view_drawing.h"
#include <algorithm>
#include <cassert>
#include <type_traits>
#ifdef N64
#include "claim_lines.h"
#endif

namespace corncob::graphics {

namespace {
// Room for `count` more elements at the buffer's end, about to be written: on the N64, its data cache's lines there.
template<class element_type>
void claim(std::vector<element_type> &buffer, size_t const count) noexcept {
#ifdef N64
  n64::claim_ahead(buffer, count);
#else
  static_cast<void>(buffer);
  static_cast<void>(count);
#endif
}
// The commands depth_raster draws, each in one view
template<class command_type>
bool constexpr is_shape{std::is_same_v<command_type, view_drawing::polygon> || std::is_same_v<command_type, view_drawing::line>
                        || std::is_same_v<command_type, view_drawing::point> || std::is_same_v<command_type, view_drawing::disc>
                        || std::is_same_v<command_type, view_drawing::ball>};
} // namespace

void view_drawing::recorder::polygon(std::span<view_point const> const points, colour_index const colour, std::optional<double> const surface_depth) {
  claim(list.commands, 1);
  list.commands.emplace_back(view_drawing::polygon{view, list.vertices.size(), points.size(), colour, surface_depth});
  claim(list.vertices, points.size());
  list.vertices.insert(list.vertices.end(), points.begin(), points.end());
}
void view_drawing::recorder::line(view_point const a, view_point const b, colour_index const colour, std::optional<double> const surface_depth) {
  claim(list.commands, 1);
  list.commands.emplace_back(view_drawing::line{view, view_point{a}, view_point{b}, colour, surface_depth});
}
void view_drawing::recorder::point(view_point const &position, colour_index const colour, double const footprint_scale) {
  claim(list.commands, 1);
  list.commands.emplace_back(view_drawing::point{view, view_point{position}, colour, footprint_scale});
}
void view_drawing::recorder::disc(view_point const centre, double const diameter, colour_index const colour, std::optional<double> const surface_depth) {
  claim(list.commands, 1);
  list.commands.emplace_back(view_drawing::disc{view, view_point{centre}, diameter, colour, surface_depth});
}
void view_drawing::recorder::ball(view_point const centre, double const diameter, colour_index const colour) {
  claim(list.commands, 1);
  list.commands.emplace_back(view_drawing::ball{view, view_point{centre}, diameter, colour});
}

void view_drawing::begin(std::span<perspective_view const> const views) {
  /// Keep the buffers' capacity from frame to frame
  shown = views;
  commands.clear();
  vertices.clear();
  glow = 0;
}
unsigned int view_drawing::index(perspective_view const &view) const noexcept {
  auto const result{static_cast<unsigned int>(&view - shown.data())};
  assert(result < shown.size());
  return result;
}
view_drawing::recorder view_drawing::in(perspective_view const &view) {
  return {*this, index(view)};
}
void view_drawing::star(perspective_view const &view, screen_point const &position, colour_index const colour) {
  claim(commands, 1);
  commands.emplace_back(flat_point{index(view), screen_point{position}, colour});
}
void view_drawing::set_haze(bool const on) {
  commands.emplace_back(haze{on});
}
void view_drawing::set_light(std::optional<sun_light> const &light) {
  commands.emplace_back(lighting{light});
}
void view_drawing::set_glow(uint8_t const value) {
  if(value == glow) return;
  glow = value;
  commands.emplace_back(glow_level{value});
}
void view_drawing::clear_depth_buffer() {
  commands.emplace_back(clear_depth{});
}

bool view_drawing::stippled(size_t const index) const noexcept {
  return std::visit([](auto const &command){
    using command_type = std::remove_cvref_t<decltype(command)>;
    if constexpr(is_shape<command_type>) {
      return command.colour > 15;
    } else {
      return false;
    }
  }, commands[index]);
}
bool view_drawing::setting(size_t const index) const noexcept {
  return std::holds_alternative<haze>(commands[index]) || std::holds_alternative<lighting>(commands[index]) || std::holds_alternative<glow_level>(commands[index]);
}

unsigned int view_drawing::shape_view(size_t const index) const noexcept {
  return std::visit([](auto const &command){
    using command_type = std::remove_cvref_t<decltype(command)>;
    if constexpr(is_shape<command_type>) {
      return command.view;
    } else {
      return no_view;
    }
  }, commands[index]);
}
void view_drawing::draw_shape(size_t const index, depth_raster &raster) const {
  std::visit([&](auto const &command){
    using command_type = std::remove_cvref_t<decltype(command)>;
    if constexpr(std::is_same_v<command_type, polygon>) {
      raster.polygon(std::span{vertices}.subspan(command.first, command.count), command.colour, command.surface_depth);
    } else if constexpr(std::is_same_v<command_type, line>) {
      raster.line(view_point{command.from}, view_point{command.to}, command.colour, command.surface_depth);
    } else if constexpr(std::is_same_v<command_type, point>) {
      raster.point(command.position, command.colour, command.footprint_scale);
    } else if constexpr(std::is_same_v<command_type, disc>) {
      raster.disc(view_point{command.centre}, command.diameter, command.colour, command.surface_depth);
    } else if constexpr(std::is_same_v<command_type, ball>) {
      raster.ball(view_point{command.centre}, command.diameter, command.colour);
    }
  }, commands[index]);
}

std::pair<int, int> view_drawing::rows(size_t const index, indexed_framebuffer &target, std::vector<float> &depth, random_source &random) const {
  auto const view{shape_view(index)};
  if(view == no_view) {
    if(auto const *const point{std::get_if<flat_point>(&commands[index])}) return {point->position.y, point->position.y + 1};
    return {0, static_cast<int>(target.height)};
  }
  depth_raster const raster{target, depth, shown[view], random};
  return std::visit([&](auto const &command)->std::pair<int, int> {
    using command_type = std::remove_cvref_t<decltype(command)>;
    if constexpr(std::is_same_v<command_type, polygon>) {
      return raster.polygon_rows(std::span{vertices}.subspan(command.first, command.count));
    } else if constexpr(std::is_same_v<command_type, line>) {
      return raster.line_rows(view_point{command.from}, view_point{command.to});
    } else if constexpr(std::is_same_v<command_type, point>) {
      return raster.point_rows(command.position);
    } else if constexpr(std::is_same_v<command_type, disc> || std::is_same_v<command_type, ball>) {
      // A ball covers the rows of a disc of its size, fringe and all.
      return raster.disc_rows(view_point{command.centre}, command.diameter);
    } else {
      return {0, static_cast<int>(target.height)};
    }
  }, commands[index]);
}

void view_drawing::draw(size_t const first, size_t const last, indexed_framebuffer &target, std::vector<float> &depth,
                        std::span<row_band const> const bands, random_source &random, std::span<std::pair<int, int> const> const reach) const {
  for(size_t i{first}; i != last; ++i) {
    if(auto const view{shape_view(i)}; view != no_view) {
      for(auto const &band : bands) {
        if(!reach.empty() && (band.bottom <= reach[i].first || reach[i].second <= band.top)) continue;
        depth_raster raster{target, depth, shown[view], random, band};
        draw_shape(i, raster);
      }
      continue;
    }
    for(auto const &band : bands) {
      std::visit([&](auto const &command){
        using command_type = std::remove_cvref_t<decltype(command)>;
        if constexpr(std::is_same_v<command_type, flat_point>) {
          // An overlay writes its palette colour alone, so the frame's own full-colour target draws it in any band.
          if(command.position.y >= band.top && command.position.y < band.bottom) {
            graphics::raster{target, shown[command.view].bounds, random}.point(command.position, command.colour);
          }
        } else if constexpr(std::is_same_v<command_type, haze>) {
          if(band.colour) band.colour->hazed = command.on;
        } else if constexpr(std::is_same_v<command_type, lighting>) {
          if(band.colour) band.colour->light = command.light;
        } else if constexpr(std::is_same_v<command_type, glow_level>) {
          if(band.colour) band.colour->glow = command.value;
        } else if constexpr(std::is_same_v<command_type, clear_depth>) {
          auto const begin{depth.begin() + static_cast<ptrdiff_t>(band.top) * target.width};
          std::fill(begin, begin + static_cast<ptrdiff_t>(band.bottom - band.top) * target.width, 0.0f);
        }
      }, commands[i]);
    }
  }
}

} // namespace corncob::graphics
