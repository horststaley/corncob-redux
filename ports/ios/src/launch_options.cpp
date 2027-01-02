#include "launch_options.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include "game/flight_scene.h"
#include "platform/key_codes.h"
#include "world/theatre_catalog.h"

namespace corncob::ios {

namespace {

double number(std::string_view const name, std::string_view const value) {
  // libc++ reads no floating point with from_chars yet; strtod reads the C locale's numbers, which is all an app has.
  std::string const text{value};
  char *end{nullptr};
  double const result{std::strtod(text.c_str(), &end)};
  if(text.empty() || std::isspace(static_cast<unsigned char>(text.front())) || end != text.c_str() + text.size() || !std::isfinite(result)) {
    throw std::invalid_argument{"--" + std::string{name} + " must be a number"};
  }
  return result;
}

unsigned int whole(std::string_view const name, std::string_view const value) {
  unsigned int result{0};
  auto const [end, error]{std::from_chars(value.data(), value.data() + value.size(), result)};
  if(error != std::errc{} || end != value.data() + value.size()) throw std::invalid_argument{"--" + std::string{name} + " must be a whole number"};
  return result;
}

} // anonymous namespace

launch_options parse_launch_options(std::span<std::string const> const arguments) {
  launch_options options;
  for(std::string_view const argument : arguments) {
    // Xcode and the system add arguments of their own, each starting with a single dash, such as -NSDocumentRevisionsDebugMode.
    if(!argument.starts_with("--")) continue;
    auto const equals{argument.find('=')};
    auto const name{argument.substr(2, equals == std::string_view::npos ? std::string_view::npos : equals - 2)};
    bool const valued{equals != std::string_view::npos};
    auto const value{valued ? argument.substr(equals + 1) : std::string_view{}};
    auto needs_value{[&]{
      if(!valued || value.empty()) throw std::invalid_argument{"--" + std::string{name} + " needs a value"};
    }};
    if(name == "theatre") {
      needs_value();
      options.theatre = value;
      options.theatre_chosen = true;
      world::find_theatre(options.theatre);
    } else if(name == "skip-intro") {
      options.skip_intro = true;
    } else if(name == "renderer") {
      needs_value();
      if(value != "cpu" && value != "gpu") throw std::invalid_argument{"--renderer must be cpu or gpu"};
      options.renderer = value == "gpu" ? graphics::renderer_kind::gpu : graphics::renderer_kind::cpu;
    } else if(name == "resolution") {
      needs_value();
      auto const separator{value.find('x')};
      if(separator == std::string_view::npos) throw std::invalid_argument{"--resolution must be WIDTHxHEIGHT"};
      render::video_size const size{whole(name, value.substr(0, separator)), whole(name, value.substr(separator + 1))};
      using limits = render::resolution_limits;
      if(size.width < limits::minimum_width || size.height < limits::minimum_height || size.width > limits::maximum_width || size.height > limits::maximum_height) {
        throw std::invalid_argument{"--resolution must be between 160x100 and 7680x4320"};
      }
      options.resolution = size;
    } else if(name == "scene") {
      needs_value();
      if(!game::find_flight_scene(value)) throw std::invalid_argument{"--scene must be white-sands-landing, cobworks-aisle or snowmall-walk"};
      options.scene = value;
    } else if(name == "hold-at") {
      needs_value();
      options.hold_at = number(name, value);
      if(options.hold_at < 0) throw std::invalid_argument{"--hold-at must not be negative"};
    } else if(name == "frame-times") {
      needs_value();
      options.frame_times = value;
    } else if(name == "seconds") {
      needs_value();
      options.seconds = number(name, value);
      if(options.seconds < 0) throw std::invalid_argument{"--seconds must not be negative"};
    } else if(name == "simulate-tilt") {
      needs_value();
      // The last given counts.
      options.tilt_wave = false;
      options.tilt_shaky = false;
      options.tilt_walk = false;
      options.tilt_roll.reset();
      options.tilt_back.reset();
      if(value == "wave") {
        options.tilt_wave = true;
      } else if(value == "shaky") {
        options.tilt_shaky = true;
      } else if(value == "walk") {
        options.tilt_walk = true;
      } else {
        auto const comma{value.find(',')};
        if(comma == std::string_view::npos) throw std::invalid_argument{"--simulate-tilt must be wave, shaky, walk or ROLL,BACK in degrees"};
        options.tilt_roll = number(name, value.substr(0, comma));
        options.tilt_back = number(name, value.substr(comma + 1));
      }
    } else if(name == "raw-tilt") {
      options.raw_tilt = true;
    } else if(name == "press") {
      needs_value();
      // KEY@SECONDS, comma-separated: enter, escape, space, f2, pagedown, up, down, left, right, or a letter.
      for(auto rest{value}; !rest.empty();) {
        auto const comma{rest.find(',')};
        auto const item{rest.substr(0, comma)};
        rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
        auto const at{item.find('@')};
        if(at == std::string_view::npos) throw std::invalid_argument{"--press takes KEY@SECONDS, comma-separated"};
        auto const key_name{item.substr(0, at)};
        int code{platform::key::unbound};
        if(key_name == "enter") code = platform::key::enter;
        else if(key_name == "escape") code = platform::key::escape;
        else if(key_name == "space") code = platform::key::space;
        else if(key_name == "f2") code = platform::key::function(2);
        else if(key_name == "pagedown") code = platform::key::page_down;
        else if(key_name == "up") code = platform::key::up;
        else if(key_name == "down") code = platform::key::down;
        else if(key_name == "left") code = platform::key::left;
        else if(key_name == "right") code = platform::key::right;
        else if(key_name.size() == 1 && key_name.front() >= 'a' && key_name.front() <= 'z') code = platform::key::letter(static_cast<char>(key_name.front() - 'a' + 'A'));
        else throw std::invalid_argument{"--press has no key " + std::string{key_name}};
        double const seconds{number(name, item.substr(at + 1))};
        if(seconds < 0) throw std::invalid_argument{"--press takes a time of 0 seconds or more"};
        // In time order, so that a frame late for several presses makes them in the order they were due.
        auto const later{std::ranges::upper_bound(options.presses, seconds, {}, &launch_options::timed_key::at)};
        options.presses.insert(later, {code, seconds});
      }
    } else if(name == "parked") {
      options.parked = true;
    } else if(name == "throttle-up") {
      needs_value();
      options.throttle_seconds = number(name, value);
      if(options.throttle_seconds < 0) throw std::invalid_argument{"--throttle-up must not be negative"};
    } else if(name == "capture") {
      needs_value();
      options.capture = value;
    } else if(name == "capture-at") {
      needs_value();
      options.capture_at = number(name, value);
      if(options.capture_at < 0) throw std::invalid_argument{"--capture-at must not be negative"};
    } else if(name == "no-sound") {
      options.no_sound = true;
    } else if(name == "no-music") {
      options.no_music = true;
    } else if(name == "no-controls") {
      options.no_controls = true;
    } else if(name == "show-more") {
      options.show_more = true;
    } else if(name == "tell-taps") {
      options.tell_taps = true;
    } else if(name == "show-slides") {
      needs_value();
      if(value != "open" && value != "brakes") throw std::invalid_argument{"--show-slides must be open or brakes"};
      options.slides = value == "open" ? slides_shown::open : slides_shown::brakes;
    } else if(name == "save-dir") {
      needs_value();
      options.save_directory = std::filesystem::path{value};
    } else if(name == "telemetry") {
      needs_value();
      if(value != "on" && value != "off") throw std::invalid_argument{"--telemetry must be on or off"};
      options.telemetry = value == "on";
    } else if(name == "crash-at") {
      needs_value();
      options.crash_at = number(name, value);
      if(options.crash_at < 0) throw std::invalid_argument{"--crash-at must not be negative"};
    } else if(name == "stall-in-one") {
      options.stall_in_one = true;
    } else if(name == "stall-chip") {
      needs_value();
      auto const at{value.find('@')};
      if(at == std::string_view::npos) throw std::invalid_argument{"--stall-chip takes SECONDS@SECONDS, how long and when"};
      options.stall_for = number(name, value.substr(0, at));
      options.stall_at = number(name, value.substr(at + 1));
      if(options.stall_for <= 0 || options.stall_for > 60 || options.stall_at < 0) throw std::invalid_argument{"--stall-chip takes up to 60 seconds, from 0 or later"};
    } else {
      throw std::invalid_argument{"no --" + std::string{name} + " option"};
    }
  }
  if(!options.scene.empty() && options.theatre_chosen) throw std::invalid_argument{"--scene flies its own theatre; leave out --theatre"};
  if(options.hold_at >= 0 && options.scene.empty()) throw std::invalid_argument{"--hold-at holds a scene; it needs --scene"};
  if(options.capture.empty() != (options.capture_at < 0)) throw std::invalid_argument{"--capture and --capture-at go together"};
  if(options.tilt_walk && !options.scene.empty()) throw std::invalid_argument{"--simulate-tilt=walk walks free flight's pilot; it can't fly a --scene"};
  if(options.parked && (options.made_up_tilt() || !options.scene.empty())) throw std::invalid_argument{"--parked starts free flight on the ground; it can't go with --simulate-tilt or --scene"};
  if(options.raw_tilt && !options.tilt_wave && !options.tilt_shaky) throw std::invalid_argument{"--raw-tilt needs --simulate-tilt=wave or shaky"};
  return options;
}

} // namespace corncob::ios
