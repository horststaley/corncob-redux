#pragma once

#include <array>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
#include "flight/controls.h"
#include "game/session.h"
#include "graphics/scene.h"
#include "render/framebuffer.h"
#include "resources/cockpit_mask.h"

namespace corncob::game {

// What a player's flight instruments read, for the renderer to show.
// A line of readings, two spaces between them, as rows of at most so many letters each.
std::vector<std::string_view> reading_rows(std::string_view text, size_t longest);
graphics::instrument_telemetry flight_readings(session const &game, flight::control_input const &controls);

// Two players' views of one game, the first's above the second's with a dark line between, each half drawn by a renderer
// of its own, by the processor or the graphics card as the settings have it, with their readings along its top.
class split_screen {
private:
  std::array<graphics::scene_renderer, 2> renderers;
  std::array<render::framebuffer, 2> halves;
  std::span<uint8_t const> font;
  std::optional<graphics::scene_settings> fallback;
  graphics::world_backend *backend{nullptr};
  render::rgba_pixel lettering;                                                // The readings' colour: green, or white on a monochrome screen.

  void draw_half(unsigned int player, session &game, flight::control_input const &controls, bool replacement_models);

public:
  // The font is the interface's, 8 pixels high, and must outlast this.
  split_screen(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, std::span<uint8_t const> font,
               render::video_mode video = render::video_mode::ega);
  // The settings' resolution is the whole picture's; its height is halved for each view.
  void configure(graphics::scene_settings settings);
  // What both halves are drawn with, by the processor, from the picture in which the graphics card fails.
  void configure_fallback(graphics::scene_settings settings);
  void attach(graphics::world_backend *backend) noexcept;
  // Draws both players' views into the output; paused, nothing in them moves. The game comes back with the player
  // selected that was.
  void render(session &game, std::array<flight::control_input, 2> const &controls, bool replacement_models, render::framebuffer &output);
};

} // namespace corncob::game
