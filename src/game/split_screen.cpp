#include "split_screen.h"
#include <algorithm>
#include "game/two_players.h"

namespace corncob::game {

namespace {

void draw_line(render::framebuffer &target, std::span<uint8_t const> const font, std::string_view const text, render::rgba_pixel const &lettering) {
  /// Lettering with a black edge below and to the right, a whole multiple of the font's size, as large as fits on one row;
  /// where not even the font's own size does, on as many rows as it takes
  unsigned int const scale{std::max(1u, std::min(target.height / 175, target.width / (8 * (static_cast<unsigned int>(text.size()) + 1))))};
  auto draw{[&](std::string_view const row, unsigned int const across, unsigned int const down, render::rgba_pixel const colour){
    for(unsigned int y{0}; y != 8 * scale; ++y) {
      for(unsigned int x{0}; x != 8 * scale * row.size(); ++x) {
        auto const bits{font[static_cast<unsigned char>(row[x / (8 * scale)]) * 8 + y / scale]};
        if((bits & (128u >> (x / scale % 8))) == 0 || x + across >= target.width || y + down >= target.height) continue;
        target.pixels[(y + down) * target.width + x + across] = colour;
      }
    }
  }};
  unsigned int const margin{4 * scale};
  size_t const longest{std::max(target.width / (8 * scale), 2u) - 1};
  unsigned int down{margin};
  for(auto const row : reading_rows(text, longest)) {
    draw(row, margin + scale, down + scale, {0, 0, 0});
    draw(row, margin, down, lettering);
    down += 9 * scale;
  }
}

} // anonymous namespace

graphics::instrument_telemetry flight_readings(session const &game, flight::control_input const &controls) {
  return {
    .aircraft{game.craft()},
    .controls{controls},
    .paused{game.is_paused()},
    .completed{game.statistics().objectives_completed != 0},
    .autopilot{game.autopilot_engaged()},
    .low_altitude{game.low_altitude_warning()},
    .timer{static_cast<uint16_t>(game.timer())},
    .bombs{game.bomb_supply()},
    .rocket_colour{game.rocket_indicator_colour()},
    .damage{&game.aircraft_damage()},
  };
}

std::vector<std::string_view> reading_rows(std::string_view text, size_t const longest) {
  /// Rows end between two readings, no name parted from its number, or failing that between words
  std::vector<std::string_view> rows;
  while(text.size() > longest) {
    size_t end{longest};
    while(end != 0 && !(text.substr(end).starts_with("  ") && end + 2 < text.size() && text[end + 2] >= 'A')) --end;
    if(end == 0) end = text.rfind(' ', longest);
    if(end == 0 || end == std::string_view::npos) end = longest;
    rows.push_back(text.substr(0, end));
    text.remove_prefix(end);
    text.remove_prefix(std::min({text.find_first_not_of(' '), size_t{2}, text.size()}));
  }
  rows.push_back(text);
  return rows;
}

split_screen::split_screen(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit,
                           std::span<uint8_t const> const font, render::video_mode const video) :
  renderers{graphics::scene_renderer{geometry, cockpit, video}, graphics::scene_renderer{geometry, cockpit, video}},
  font{font},
  lettering{video == render::video_mode::hercules ? render::rgba_pixel{255, 255, 255} : graphics::hud_green} {
}
void split_screen::configure(graphics::scene_settings settings) {
  fallback.reset();
  settings.resolution.height /= 2;
  for(auto &renderer : renderers) renderer.configure(settings);
}
void split_screen::configure_fallback(graphics::scene_settings settings) {
  fallback = settings;
  settings.resolution.height /= 2;
  for(auto &renderer : renderers) renderer.configure_fallback(settings);
}
void split_screen::attach(graphics::world_backend *const value) noexcept {
  backend = value;
  for(auto &renderer : renderers) renderer.attach(value);
}
void split_screen::draw_half(unsigned int const player, session &game, flight::control_input const &controls, bool const replacement_models) {
  game.select(player);
  auto const readings{flight_readings(game, controls)};
  auto const *const panel{game.player() == player_mode::in_aircraft ? &readings : nullptr};
  auto const observer{game.render_camera(replacement_models)};
  if(game.is_paused()) {
    renderers[player].preview(game.world(), observer, game.frame_number(), readings.timer, game.random_stream(), halves[player], panel);
  } else {
    renderers[player].render(game.world(), observer, game.frame_number(), readings.timer, game.random_stream(), halves[player], panel);
  }
  draw_line(halves[player], font, flight_line(game), lettering);
}
void split_screen::render(session &game, std::array<flight::control_input, 2> const &controls, bool const replacement_models, render::framebuffer &output) {
  unsigned int const selected{game.selected_player()};
  auto draw{[&]{
    for(unsigned int player{0}; player != renderers.size(); ++player) draw_half(player, game, controls[player], replacement_models);
  }};
  draw();
  if(fallback && backend && !backend->failure().empty()) {
    // The card having failed at one half, both are drawn again alike.
    configure(graphics::scene_settings{*fallback});
    draw();
  }
  game.select(selected);
  output.width = halves[0].width;
  output.height = halves[0].height + halves[1].height;
  output.pixels.resize(halves[0].pixels.size());
  std::ranges::copy(halves[0].pixels, output.pixels.begin());
  output.pixels.insert(output.pixels.end(), halves[1].pixels.begin(), halves[1].pixels.end());
  // Thinner than the readings' margin, which goes by the width where the picture is tall.
  unsigned int const line{std::max(std::min(output.height / 350, output.width / 300), 1u)};
  auto const middle{output.pixels.begin() + static_cast<std::ptrdiff_t>(halves[0].pixels.size())};
  std::fill(middle - static_cast<std::ptrdiff_t>(line * output.width), middle + static_cast<std::ptrdiff_t>(line * output.width), render::rgba_pixel{0, 0, 0});
}

} // namespace corncob::game
