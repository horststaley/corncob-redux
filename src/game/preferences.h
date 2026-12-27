#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "graphics/scene.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"

namespace corncob::game {

enum class control_context {
  flight,
  walking,
  both
};
enum class control_id {
  roll_left,
  roll_right,
  pitch_up,
  pitch_down,
  rudder_left,
  rudder_right,
  brakes,
  throttle_up,
  throttle_down,
  forward,
  backward,
  strafe_left,
  strafe_right,
  jump,
  drop_through,
  gun,
  pistol,
  cannon,
  missile,
  autopilot,
  flaps,
  rocket,
  eject,
  parachute,
  remote,
  rear,
  cockpit,
  ground,
  look,
  map,
  rescue,
  messages,
  pause,
  bomb,
  charge,
  detonate,
  sound,
  fast_forward,
  first_person,
  third_person,
  turn_left,
  turn_right,
  look_up,
  look_down,
};
// How many controls there are: look_down is the last.
inline constexpr std::size_t control_count{static_cast<std::size_t>(control_id::look_down) + 1};
struct control_binding {
  control_id id;
  std::string name;
  control_context context;
  int key;
  int alternate{-1};
  int mouse{-1};

  bool matches_key(int const code) const noexcept {
    return code >= 0 && (key == code || alternate == code);
  }
  // Whether both can act at once, so that a key can't be for each: one for flight and one for walking can share it.
  bool meets(control_binding const &other) const noexcept {
    return context == other.context || context == control_context::both || other.context == control_context::both;
  }
};
std::vector<control_binding> default_bindings();
std::string binding_name(control_binding const &binding);

// The modern looks, each on or off as the player chose it. One never chosen follows the renderer drawing the 3D views:
// on while the GPU draws them, and its CPU default while the CPU does. A new look starts on with the GPU when it lands;
// the player can still turn it off in Options or with its flag.
enum class look_id : uint8_t {
  runway_detail,
  haze,
  sun_lighting,
  smooth_edges,
  glow,
  living_people,
  aircraft_shadows,
  replacement_models,
  sharp_instruments,
  building_shadows,
  clouds,
  time_of_day_skies,
  prop_vapour,
  dust_smoke,
  ground_texture,
};
struct look_entry {
  look_id id;
  char const *name;                                                            // Its settings-file key; its flag is the same with hyphens.
  bool graphics::scene_settings::*value;
  bool cpu_default;
};
inline constexpr std::array<look_entry, 15> modern_looks{{
  {look_id::runway_detail, "runway_detail", &graphics::scene_settings::runway_detail, false},
  {look_id::haze, "haze", &graphics::scene_settings::haze, false},
  {look_id::sun_lighting, "sun_lighting", &graphics::scene_settings::sun_lighting, false},
  {look_id::smooth_edges, "smooth_edges", &graphics::scene_settings::smooth_edges, false},
  {look_id::glow, "glow", &graphics::scene_settings::glow, false},
  {look_id::living_people, "living_people", &graphics::scene_settings::living_people, false},
  {look_id::aircraft_shadows, "aircraft_shadows", &graphics::scene_settings::aircraft_shadows, false},
  {look_id::replacement_models, "replacement_models", &graphics::scene_settings::replacement_models, false},
  {look_id::sharp_instruments, "sharp_instruments", &graphics::scene_settings::sharp_instruments, false},
  {look_id::building_shadows, "building_shadows", &graphics::scene_settings::building_shadows, false},
  {look_id::clouds, "clouds", &graphics::scene_settings::clouds, false},
  {look_id::time_of_day_skies, "time_of_day_skies", &graphics::scene_settings::time_of_day_skies, false},
  {look_id::prop_vapour, "prop_vapour", &graphics::scene_settings::prop_vapour, false},
  {look_id::dust_smoke, "dust_smoke", &graphics::scene_settings::dust_smoke, false},
  {look_id::ground_texture, "ground_texture", &graphics::scene_settings::ground_texture, false},
}};
static_assert([]{
  for(size_t i{0}; i < modern_looks.size(); ++i) if(static_cast<size_t>(modern_looks[i].id) != i) return false;
  return true;
}(), "modern_looks lists the looks in look_id order");

// A look's command-line flag: its name with hyphens, such as "smooth-edges".
std::string look_flag(look_entry const &look);

// A mission as last flown: its world, "training" for the training mission, the airfield it left from, if known, and who
// flew it, whose name is empty for the trainee. Training belongs to no world, so it keeps the group it was flown in.
struct flown_mission {
  std::string theatre;
  std::optional<unsigned int> airfield{};
  std::string pilot;
  world::theatre_group trained_in{world::theatre_group::earth};

  bool training() const noexcept;
  world::theatre_group group() const;
  bool operator==(flown_mission const &) const = default;
};

struct preferences {
  static double constexpr minimum_mouse_sensitivity{1};
  static double constexpr maximum_mouse_sensitivity{200};
  graphics::scene_settings scene{.chase_hud{true}};                            // The third-person view's HUD is on unless turned off.
  bool window_resolution{true};
  bool fullscreen{false};
  double music_volume{100.0};
  double effects_volume{100.0};
  double mouse_sensitivity{24.0};                                              // Angle units per physical mouse pixel; full turn = 65536.
  bool invert_mouse{false};
  bool sustained_fire{false};                                                  // Aircraft guns keep their full rate instead of slowing.
  std::vector<control_binding> bindings{default_bindings()};
  std::array<std::optional<bool>, modern_looks.size()> looks{};                // Each look as chosen, or none if never chosen.
  world::theatre_group world_group{world::theatre_group::earth};               // The campaign or world group the menus last showed.
  bool classic_menus{false};                                                   // The original's menus alone, as they were.
  std::optional<flown_mission> last_mission;                                   // To fly again, or none before the first.
  bool gpu_drawing{false};                                                     // Whether the GPU renderer draws the 3D views. Not saved.
  // Sets each look in target as chosen, or else to the default of the renderer drawing: the GPU, or else the CPU.
  void apply_looks(graphics::scene_settings &target, bool gpu) const noexcept;
  // Sets each look in scene for the renderer drawing, gpu_drawing.
  void resolve_looks() noexcept;
  // Records the player's choice of a look, which then wins over either renderer's default.
  void choose(look_id look, bool on) noexcept;
  bool chosen(look_id look) const noexcept;
  static preferences load(std::filesystem::path const &path);
  void save(std::filesystem::path const &path) const;
};

} // namespace corncob::game
