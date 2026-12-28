#include "preferences.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>
#include "platform/key_codes.h"
#include "platform/storage.h"

namespace corncob::game {

namespace {

namespace keys = platform::key;

// The settings file's names for world::theatre_group, in its order.
std::array<std::string_view, 3> constexpr world_group_names{"earth", "other_worlds", "practice"};

std::optional<world::theatre_group> group_named(std::string_view const name) noexcept {
  auto const found{std::ranges::find(world_group_names, name)};
  if(found == world_group_names.end()) return std::nullopt;
  return static_cast<world::theatre_group>(found - world_group_names.begin());
}

// Older files saved every look as 1 or 0, chosen or not: a 0 reads as never chosen, unless the look was on by default.
std::optional<bool> legacy_choice(bool const saved, bool const was_default) noexcept {
  if(saved || was_default) return saved;
  return std::nullopt;
}
// Whether a look was on by default when files saved it as 1 or 0: the replacement models alone, until GEN-74.
bool legacy_default(look_id const look) noexcept {
  return look == look_id::replacement_models;
}

control_binding binding(control_id const id, std::string name, control_context const context, int const key, int const alternate = keys::unbound, int const mouse = -1) {
  return {
    .id{id},
    .name{std::move(name)},
    .context{context},
    .key{key},
    .alternate{alternate},
    .mouse{mouse},
  };
}

// The controls that turn the pilot and look up and down came after the others: where a settings file has no line for one, it
// gives up those of its keys that the file has for another control acting at the same time, as binding them now would take
// them from it.
void yield_saved_keys(std::vector<control_binding> &bindings, std::vector<bool> const &saved) {
  for(auto i{static_cast<size_t>(control_id::turn_left)}; i < bindings.size(); ++i) {
    if(saved[i]) continue;
    auto &newer{bindings[i]};
    for(size_t other{0}; other < bindings.size(); ++other) {
      if(!saved[other] || !newer.meets(bindings[other])) continue;
      if(bindings[other].matches_key(newer.key)) newer.key = keys::unbound;
      if(bindings[other].matches_key(newer.alternate)) newer.alternate = keys::unbound;
      if(bindings[other].mouse == newer.mouse) newer.mouse = -1;
    }
  }
}

} // anonymous namespace

std::vector<control_binding> default_bindings() {
  using enum control_id;
  using enum control_context;
  // GLFW's portable key codes: printable keys are ASCII; named keys occupy 256 and above.
  return {
    binding(roll_left, "Roll left", flight, keys::left, keys::keypad_4), binding(roll_right, "Roll right", flight, keys::right, keys::keypad_6),
    binding(pitch_up, "Pitch up", flight, keys::down, keys::keypad_2), binding(pitch_down, "Pitch down", flight, keys::up, keys::keypad_8),
    binding(rudder_left, "Rudder left", flight, 'Z', keys::keypad_7), binding(rudder_right, "Rudder right", flight, 'X', keys::keypad_9),
    binding(brakes, "Wheel brakes", flight, '.', keys::keypad_0), binding(throttle_up, "Throttle up", flight, '=', keys::keypad_add),
    binding(throttle_down, "Throttle down", flight, '-', keys::keypad_subtract),
    binding(forward, "Walk forward", walking, 'W'), binding(backward, "Walk backward", walking, 'S'),
    binding(strafe_left, "Strafe left", walking, 'A'), binding(strafe_right, "Strafe right", walking, 'D'),
    binding(jump, "Jump", walking, ' '), binding(drop_through, "Drop through platform", walking, keys::left_control),
    binding(gun, "Machine guns", flight, ' ', -1, 0), binding(pistol, "Pistol", walking, -1, -1, 0),
    binding(cannon, "Heavy cannon", flight, keys::left_shift), binding(missile, "Missiles", flight, 'C', -1, 1),
    binding(autopilot, "Autopilot", flight, 'A'), binding(flaps, "Flaps", flight, 'F'), binding(rocket, "Rocket booster", flight, 'I'),
    binding(eject, "Leave aircraft / eject", flight, 'E'), binding(parachute, "Open parachute", both, 'Q'),
    binding(remote, "Remote aircraft control", both, keys::caps_lock), binding(rear, "Rear view", flight, 'R'),
    binding(cockpit, "Show cockpit", flight, 'L'), binding(ground, "Ground detail", both, 'G'), binding(look, "Look around", flight, keys::num_lock),
    binding(map, "Map", both, 'M'), binding(rescue, "Call rescue", walking, 'V'), binding(messages, "Radio messages", both, 'O'),
    binding(pause, "Pause / options", both, 'P'), binding(bomb, "Drop bomb", flight, 'B'),
    binding(charge, "Plant charge", walking, ';'), binding(detonate, "Detonate charges", walking, 'B'),
    binding(sound, "Sound effects", flight, 'S'),
    // append new controls to preserve indices in existing saved bindings
    binding(fast_forward, "Fast forward (hold)", both, 'T'),
    binding(first_person, "Cockpit / first person", both, keys::first_function + 5),
    binding(third_person, "Third person", both, keys::first_function + 6),
    binding(turn_left, "Turn left", walking, keys::left, keys::keypad_4), binding(turn_right, "Turn right", walking, keys::right, keys::keypad_6),
    binding(look_up, "Look up", walking, keys::up, keys::keypad_8), binding(look_down, "Look down", walking, keys::down, keys::keypad_2),
  };
}
std::string binding_name(control_binding const &binding) {
  auto name{[](int const key)->std::string {
    if(key == -1) return "Unbound";
    if(key == 32) return "Space";
    if(key >= 33 && key <= 126) return std::string(1, static_cast<char>(key));
    if(key >= keys::keypad_0 && key <= keys::keypad_9) return "KP" + std::to_string(key - keys::keypad_0);
    if(key == keys::keypad_add) return "KP+";
    if(key == keys::keypad_subtract) return "KP-";
    switch(key) {
    case 262:
      return "Right";
    case 263:
      return "Left";
    case 264:
      return "Down";
    case 265:
      return "Up";
    case 340:
      return "Left Shift";
    case 341:
      return "Left Ctrl";
    case 342:
      return "Left Alt";
    case 344:
      return "Right Shift";
    case 345:
      return "Right Ctrl";
    case 346:
      return "Right Alt";
    case 280:
      return "Caps Lock";
    case 282:
      return "Num Lock";
    default:
      return key >= 290 && key <= 314 ? "F" + std::to_string(key - 289) : "Key " + std::to_string(key);
    }
  }};
  std::string result{binding.key < 0 ? "" : name(binding.key)};
  if(binding.alternate >= 0) result += (result.empty() ? "" : " / ") + name(binding.alternate);
  if(binding.mouse >= 0) result += (result.empty() ? "" : " / ") + std::string{"Mouse "} + std::to_string(binding.mouse + 1);
  return result.empty() ? "Unbound" : result;
}
std::string look_flag(look_entry const &look) {
  std::string flag{look.name};
  std::ranges::replace(flag, '_', '-');
  return flag;
}
preferences preferences::load(std::filesystem::path const &path) {
  preferences result;
  std::ifstream input{path};
  std::string line;
  std::vector<bool> saved_bindings(result.bindings.size());
  while(std::getline(input, line)) {
    if(line.ends_with('\r')) line.pop_back();
    std::istringstream row{line};
    std::string name;
    row >> name;
    auto const look{std::ranges::find_if(modern_looks, [&name](look_entry const &entry){return name == entry.name;})};
    if(look != modern_looks.end()) {
      std::string value;
      row >> value;
      auto &choice{result.looks[std::to_underlying(look->id)]};
      if(value == "on" || value == "off") {
        choice = value == "on";
      } else if(value == "default") {
        choice.reset();
      } else if(int number{0}; std::istringstream{value} >> number) {
        choice = legacy_choice(number != 0, legacy_default(look->id));
      }
    } else if(name == "resolution") {
      unsigned int w{0};
      unsigned int h{0};
      if(row >> w >> h && w >= render::resolution_limits::minimum_width && h >= render::resolution_limits::minimum_height && w <= render::resolution_limits::maximum_width && h <= render::resolution_limits::maximum_height) result.scene.resolution = {w, h};
    } else if(name == "window_resolution") {
      int value{0};
      if(row >> value) result.window_resolution = value != 0;
    } else if(name == "fullscreen") {
      int value{0};
      if(row >> value) result.fullscreen = value != 0;
    } else if(name == "gunsight_size") {
      double value{0.0};
      if(row >> value && std::isfinite(value)) result.scene.gunsight_size = std::clamp(value, graphics::scene_settings::minimum_gunsight_size, graphics::scene_settings::maximum_gunsight_size);
    } else if(name == "music_volume" || name == "effects_volume") {
      double value{0.0};
      if(row >> value && std::isfinite(value)) (name == "music_volume" ? result.music_volume : result.effects_volume) = std::clamp(value, 0.0, 100.0);
    } else if(name == "fov") {
      double value{0.0};
      if(row >> value && std::isfinite(value)) result.scene.horizontal_fov = std::clamp(value, graphics::scene_settings::minimum_fov, graphics::scene_settings::maximum_fov);
    } else if(name == "draw_distance") {
      double value{0.0};
      if(row >> value && std::isfinite(value) && value >= 0) result.scene.draw_distance = std::min(value, graphics::scene_settings::maximum_draw_distance);
    } else if(name == "ground_points") {
      unsigned int value{0};
      if(row >> value) result.scene.ground_points = std::min(value, graphics::scene_settings::maximum_ground_points);
    } else if(name == "ground_range") {
      double value{0.0};
      if(row >> value && std::isfinite(value)) result.scene.ground_range = std::clamp(value, graphics::scene_settings::minimum_ground_range, graphics::scene_settings::maximum_ground_range);
    } else if(name == "renderer") {
      std::string value;
      if(row >> value && (value == "cpu" || value == "gpu")) result.scene.renderer = value == "gpu" ? graphics::renderer_kind::gpu : graphics::renderer_kind::cpu;
    } else if(name == "mouse_sensitivity") {
      double value{0.0};
      if(row >> value && std::isfinite(value)) result.mouse_sensitivity = std::clamp(value, minimum_mouse_sensitivity, maximum_mouse_sensitivity);
    } else if(name == "invert_mouse") {
      int value{0};
      if(row >> value) result.invert_mouse = value != 0;
    } else if(name == "sustained_fire") {
      int value{0};
      if(row >> value) result.sustained_fire = value != 0;
    } else if(name == "chase_hud") {
      int value{0};
      if(row >> value) result.scene.chase_hud = value != 0;
    } else if(name == "world_group") {
      std::string value;
      row >> value;
      result.world_group = group_named(value).value_or(result.world_group);
    } else if(name == "classic_menus") {
      int value{0};
      if(row >> value) result.classic_menus = value != 0;
    } else if(name == "last_mission") {
      // The world and the airfield, or training and the group it was flown in, and then the pilot.
      flown_mission mission;
      row >> mission.theatre;
      bool sound{false};
      if(mission.training()) {
        std::string value;
        row >> value;
        auto const named{group_named(value)};
        sound = named.has_value();
        mission.trained_in = named.value_or(mission.trained_in);
      } else {
        unsigned int airfield{0};
        sound = row >> airfield && airfield < world::airfield_count && (row.peek() == ' ' || row.eof()) && world::known_theatre(mission.theatre);
        mission.airfield = airfield;
      }
      if(sound) {
        row.get();                                                             // One space; a name may start with more.
        std::getline(row, mission.pilot);
        result.last_mission = std::move(mission);
      }
    } else if(name == "bind") {
      unsigned int index{0};
      int key{0};
      int alternate{0};
      int mouse{0};
      if(row >> index >> key >> alternate >> mouse && index < result.bindings.size() && keys::valid(key) && keys::valid(alternate) && mouse >= -1 && mouse <= 7) {
        auto &binding{result.bindings[index]};
        binding.key = key;
        binding.alternate = alternate;
        binding.mouse = mouse;
        saved_bindings[index] = true;
      }
    }
  }
  yield_saved_keys(result.bindings, saved_bindings);
  result.resolve_looks();
  return result;
}
bool flown_mission::training() const noexcept {
  return theatre == "training";
}
world::theatre_group flown_mission::group() const {
  /// Whose menus lead to it, and so whose pilots fly it
  return training() ? trained_in : world::group_for(theatre);
}
void preferences::apply_looks(graphics::scene_settings &target, bool const gpu) const noexcept {
  for(auto const &look : modern_looks) target.*look.value = looks[std::to_underlying(look.id)].value_or(gpu || look.cpu_default);
}
void preferences::resolve_looks() noexcept {
  apply_looks(scene, gpu_drawing);
}
void preferences::choose(look_id const look, bool const on) noexcept {
  looks[std::to_underlying(look)] = on;
  scene.*modern_looks[std::to_underlying(look)].value = on;
}
bool preferences::chosen(look_id const look) const noexcept {
  return looks[std::to_underlying(look)].has_value();
}
void preferences::save(std::filesystem::path const &path) const {
  std::ostringstream text;
  text << "# Corncob Redux settings; key codes follow GLFW.\nresolution " << scene.resolution.width << ' ' << scene.resolution.height
    << "\nfullscreen " << fullscreen << "\ngunsight_size " << scene.gunsight_size << "\nmusic_volume " << music_volume << "\neffects_volume " << effects_volume
    << "\nwindow_resolution " << window_resolution << "\nfov " << scene.horizontal_fov << "\ndraw_distance " << scene.draw_distance
    << "\nground_points " << scene.ground_points << "\nground_range " << scene.ground_range << "\nrenderer " << (scene.renderer == graphics::renderer_kind::gpu ? "gpu" : "cpu")
    << "\nmouse_sensitivity " << mouse_sensitivity << "\ninvert_mouse " << invert_mouse << "\nsustained_fire " << sustained_fire
    << "\nchase_hud " << scene.chase_hud
    << "\nclassic_menus " << classic_menus
    << "\nworld_group " << world_group_names[std::to_underlying(world_group)] << '\n';
  if(last_mission) {
    text << "last_mission " << last_mission->theatre << ' ';
    if(last_mission->training()) {
      text << world_group_names[std::to_underlying(last_mission->trained_in)];
    } else {
      text << last_mission->airfield.value_or(world::central_airfield);
    }
    text << ' ' << last_mission->pilot << '\n';
  }
  for(auto const &look : modern_looks) {
    auto const &choice{looks[std::to_underlying(look.id)]};
    text << look.name << ' ' << (!choice ? "default" : *choice ? "on" : "off") << '\n';
  }
  for(size_t i{0}; i < bindings.size(); ++i) {
    auto const &b{bindings[i]};
    text << "bind " << i << ' ' << b.key << ' ' << b.alternate << ' ' << b.mouse << '\n';
  }
  auto const contents{text.str()};
  platform::write_binary(path, {reinterpret_cast<uint8_t const *>(contents.data()), contents.size()});
}

} // namespace corncob::game
