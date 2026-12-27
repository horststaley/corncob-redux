#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "graphics/scene.h"
#include "graphics/time_of_day.h"
#include "graphics/view_drawing.h"
#include "graphics/world_backend.h"
#include "render/palette.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"
#ifdef CORNCOB_HEADLESS_GPU
#include "gpu/egl_context.h"
#include "gpu/world_renderer.h"
#endif // CORNCOB_HEADLESS_GPU

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool same_colour(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

std::string file_text(std::filesystem::path const &path) {
  std::ifstream file{path};
  return {std::istreambuf_iterator<char>{file}, {}};
}

// White Sands on short final, from the cockpit with its rear-view mirror.
graphics::camera const final_approach{
  .position{-510'000, -8'000, 5'000},
  .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
};

// The same eye, turned level towards the theatre's sun, or away from it.
graphics::camera facing_sun(world::theatre const &theatre, bool const away = false) {
  double const angle{theatre.sky.sun_angle * 2 * std::numbers::pi / 65536};
  // scene_renderer places the sun at (0, -sin a, cos a).
  std::array const sun{0.0, -std::sin(angle), std::cos(angle)};
  graphics::camera result{final_approach};
  double best{-2};
  for(unsigned int heading{0}; heading < 65536; heading += 512) {
    auto const rotation{maths::make_rotation({.heading{static_cast<maths::angle>(heading)}})};
    double const ahead{(rotation.rows[0].x * sun[0] + rotation.rows[0].y * sun[1] + rotation.rows[0].z * sun[2]) / 32768.0 * (away ? -1 : 1)};
    if(ahead > best) {
      best = ahead;
      result.attitude.heading = static_cast<maths::angle>(heading);
    }
  }
  return result;
}

void settings_checks(std::filesystem::path const &scratch) {
  /// Time-of-day skies are a modern look of their own: off while the CPU draws, on while the GPU does unless chosen off,
  /// saved, flagged as --time-of-day-skies, and a row in Options after Clouds
  using game::look_id;
  auto const &entry{game::modern_looks[std::to_underlying(look_id::time_of_day_skies)]};
  require(entry.id == look_id::time_of_day_skies && entry.value == &graphics::scene_settings::time_of_day_skies && !entry.cpu_default,
          "the time-of-day skies look entry is wrong");
  require(game::look_flag(entry) == "time-of-day-skies", "the time-of-day skies flag is not --time-of-day-skies");
  require(!game::preferences{}.scene.time_of_day_skies && !graphics::scene_settings{}.time_of_day_skies, "time-of-day skies are not off by default with the cpu");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\nclouds on\n";
  }
  auto old{game::preferences::load(scratch / "legacy.cfg")};
  require(!old.scene.time_of_day_skies && !old.chosen(look_id::time_of_day_skies), "an older settings file chose time-of-day skies");
  old.scene.renderer = graphics::renderer_kind::gpu;
  old.gpu_drawing = true;
  old.resolve_looks();
  require(old.scene.time_of_day_skies && old.scene.clouds && old.scene.haze && !old.chosen(look_id::time_of_day_skies),
          "time-of-day skies were not on by default while the gpu draws");
  old.choose(look_id::time_of_day_skies, false);
  old.resolve_looks();
  require(!old.scene.time_of_day_skies, "time-of-day skies chosen off were drawn by the gpu");
  old.save(scratch / "off.cfg");
  require(file_text(scratch / "off.cfg").contains("\ntime_of_day_skies off\n"), "time-of-day skies chosen off were not saved");
  auto reloaded{game::preferences::load(scratch / "off.cfg")};
  reloaded.gpu_drawing = true;
  reloaded.resolve_looks();
  require(reloaded.chosen(look_id::time_of_day_skies) && !reloaded.scene.time_of_day_skies, "time-of-day skies chosen off were not read back");

  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 18; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().scene.time_of_day_skies && front.options().chosen(look_id::time_of_day_skies)
          && game::preferences::load(scratch / "redux.cfg").scene.time_of_day_skies,
          "Options did not turn time-of-day skies on and save them");
  auto const &scene{front.options().scene};
  require(!scene.clouds && !scene.living_people && !scene.haze && !scene.glow && !scene.sharp_instruments && scene.renderer == graphics::renderer_kind::cpu,
          "the time-of-day skies option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.time_of_day_skies && !game::preferences::load(scratch / "redux.cfg").scene.time_of_day_skies,
          "Options did not turn time-of-day skies off again");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

struct drawn {
  render::framebuffer output;
  graphics::render_statistics statistics;
  uint32_t random{0};
};

drawn render_with(world::theatre const &theatre, graphics::camera const &eye, graphics::world_backend *const backend, bool const skies, bool const haze = true,
                  bool const glow = false) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer renderer{geometry, cockpit, render::video_mode::ega};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.renderer = backend ? graphics::renderer_kind::gpu : graphics::renderer_kind::cpu;
  settings.time_of_day_skies = skies;
  settings.haze = haze;
  settings.glow = glow;
  renderer.configure(settings);
  renderer.attach(backend);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  drawn result;
  game::session session{geometry, world::load_theatre("white_sands")};
  graphics::instrument_telemetry const telemetry{
    .aircraft{session.craft()},
    .controls{},
  };
  result.statistics = renderer.render(theatre, eye, 0, 0, random, result.output, eye.cockpit ? &telemetry : nullptr);
  result.random = random.next();
  return result;
}

bool same_counts(graphics::render_statistics const &a, graphics::render_statistics const &b) {
  return a.objects == b.objects && a.polygons == b.polygons && a.lines == b.lines && a.discs == b.discs;
}

// Notes the sky and the stars handed to it, drawing nothing.
class noting_backend final : public graphics::world_backend {
public:
  unsigned int frames{0};
  std::optional<graphics::sky_frame> skies;
  std::vector<graphics::colour_index> stars;                                   // The colours of the stars recorded.

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &) override {
    ++frames;
    skies.reset();
    if(frame.skies) skies = *frame.skies;
    stars.clear();
    for(auto const &command : drawing.recorded()) {
      if(auto const *const star{std::get_if<graphics::view_drawing::flat_point>(&command)}) stars.push_back(star->colour);
    }
  }
};

std::ostream &operator<<(std::ostream &stream, render::rgba_pixel const &colour) {
  return stream << '(' << static_cast<int>(colour.red) << ", " << static_cast<int>(colour.green) << ", " << static_cast<int>(colour.blue) << ')';
}

void tone_checks() {
  /// Each theatre's tones come from its own sky and sun: Morning's and Dusk's low suns warm their skies, Dusk's the more,
  /// and Morning's yellow disc pales towards its glow while Dusk's red one keeps the original's colour; high suns and night
  /// skies warm nothing; and each star keeps its own of the space sequence's three colours
  std::cout << std::fixed << std::setprecision(2);
  auto tones{[](std::string_view const name){
    noting_backend backend;
    render_with(world::load_theatre(name), final_approach, &backend, true);
    require(backend.frames == 1 && backend.skies, "the gpu was not handed time-of-day skies");
    auto const &result{backend.skies->tones};
    std::cout << std::left << std::setw(24) << name << std::right << (result.night ? " night" : " day  ") << " low " << result.low << " glow " << result.glow
              << " band " << result.band << " sun disc " << result.sun_disc[0] << ' ' << result.sun_disc[1] << ' ' << result.sun_disc[2] << '\n';
    return result;
  }};
  for(auto const &definition : world::theatre_catalog) tones(definition.name);
  for(auto const &definition : world::other_worlds_catalog) tones(definition.name);
  std::array<uint16_t, 3> constexpr unchanged{256, 256, 256};
  auto const morning{tones("morning")};
  auto const dusk{tones("dusk")};
  require(!morning.night && morning.low > 0.5 && morning.low < 1 && dusk.low == 1, "Morning's and Dusk's suns are not low, Dusk's the lower");
  for(auto const &warm : {morning, dusk}) {
    require(warm.glow.red > warm.glow.blue + 100 && warm.band.red > warm.band.blue + 100 && warm.band.green < warm.glow.green, "a low sun's sky is not warm");
  }
  require(morning.sun_disc != unchanged, "Morning's low yellow sun kept its colour");
  require(dusk.sun_disc == unchanged, "Dusk's red sun lost the original's colour");
  for(auto const name : {"other_worlds/morning", "other_worlds/dusk"}) {
    require(tones(name).sun_disc == (name == std::string_view{"other_worlds/dusk"} ? unchanged : morning.sun_disc), "an Other Worlds copy's disc differs from its original's");
  }
  for(auto const name : {"white_sands", "wasteland"}) {
    auto const high{tones(name)};
    require(!high.night && high.low == 0 && high.sun_disc == unchanged, "a high sun warmed the sky or its disc");
  }
  for(auto const name : {"other_worlds/midnight", "other_worlds/newatkin", "other_worlds/thin"}) {
    auto const night{tones(name)};
    require(night.night && night.low == 0 && night.sun_disc == unchanged, "a night sky was warmed");
  }
  std::array<unsigned int, 16> shares{};
  for(size_t i{0}; i != 80; ++i) {
    require(graphics::star_colour(i) == graphics::star_colour(i), "a star changed its colour");
    ++shares[graphics::star_colour(i)];
  }
  std::cout << "The star bank's 80 stars: " << shares[15] << " white, " << shares[7] << " light grey, " << shares[8] << " dark grey\n";
  require(shares[15] + shares[7] + shares[8] == 80 && shares[15] > 0 && shares[15] < shares[7] && shares[7] < shares[8], "most stars are not faint");
}

void cpu_checks() {
  /// The CPU renderer never draws time-of-day skies: its frames, what it counts and the simulation's random numbers are the
  /// same with them on; the GPU is handed them only with haze on; they change only the stars the scene records, which
  /// every night sky then shows
  for(auto const name : {"morning", "dusk", "other_worlds/midnight", "other_worlds/newatkin"}) {
    auto const theatre{world::load_theatre(name)};
    for(auto const &eye : {final_approach, facing_sun(theatre), facing_sun(theatre, true)}) {
      for(bool const haze : {false, true}) {
        auto const off{render_with(theatre, eye, nullptr, false, haze)};
        auto const on{render_with(theatre, eye, nullptr, true, haze)};
        require(std::ranges::equal(off.output.pixels, on.output.pixels, same_colour), "the cpu renderer drew time-of-day skies");
        require(same_counts(off.statistics, on.statistics) && off.random == on.random, "time-of-day skies changed what the cpu renderer drew or the simulation's numbers");
        noting_backend without;
        noting_backend with;
        auto const gpu_off{render_with(theatre, eye, &without, false, haze)};
        auto const gpu_on{render_with(theatre, eye, &with, true, haze)};
        require(without.frames == 1 && !without.skies, "the gpu was handed time-of-day skies while they were off");
        require(with.frames == 1 && with.skies.has_value() == haze, "the gpu was handed time-of-day skies without haze, or not with it");
        require(same_counts(gpu_off.statistics, gpu_on.statistics) && gpu_off.random == gpu_on.random,
                "time-of-day skies changed what the scene recorded or the simulation's numbers");
        require(std::ranges::all_of(without.stars, [](graphics::colour_index const colour){return colour == 15;}), "with time-of-day skies off a star was not white");
        if(!haze) {
          require(with.stars == without.stars, "without haze time-of-day skies changed the stars");
          continue;
        }
        if(eye.attitude.heading == final_approach.attitude.heading) {
          std::cout << name << ": " << without.stars.size() << " stars recorded off, " << with.stars.size() << " on\n";
        }
        bool const night{with.skies->tones.night};
        require(theatre.sky.stars || night || with.stars.empty(), "time-of-day skies gave stars to a day sky without them");
        require(!theatre.sky.stars || with.stars.size() == without.stars.size(), "time-of-day skies changed which stars show");
        require(std::ranges::all_of(with.stars, [](graphics::colour_index const colour){return colour == 15 || colour == 7 || colour == 8;}),
                "a star took another colour than the space sequence's");
      }
    }
    std::cout << name << ": the cpu draws the same with time-of-day skies on\n";
  }
  // New Atkinsville's night sky has no stars of its own; with time-of-day skies it shows the star bank, mostly faint.
  noting_backend new_atkinsville;
  render_with(world::load_theatre("other_worlds/newatkin"), final_approach, &new_atkinsville, true);
  require(!new_atkinsville.stars.empty() && std::ranges::count(new_atkinsville.stars, 15) * 2 < static_cast<std::ptrdiff_t>(new_atkinsville.stars.size()),
          "New Atkinsville's night shows no faint stars");
}

#ifdef CORNCOB_HEADLESS_GPU

// At 1280x700 the panel is drawn at double size below row 400; the mirror spans x 336..944, rows 508..690.
bool in_view(unsigned int const x, unsigned int const y) {
  return y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690);
}

// Draws with the GPU, noting the views it was handed.
class watching_backend final : public graphics::world_backend {
private:
  corncob::gpu::world_renderer &gpu;

public:
  std::vector<graphics::perspective_view> views;

  explicit watching_backend(corncob::gpu::world_renderer &gpu) : gpu{gpu} {}

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override {
    views.assign(frame.views.begin(), frame.views.end());
    if(!gpu.draw(frame, drawing, output)) throw std::runtime_error{gpu.failure()};
  }
};

int brightness(render::rgba_pixel const &p) {
  return p.red + p.green + p.blue;
}

struct changes {
  unsigned int view{0};                                                        // Pixels changed in the views.
  unsigned int panel{0};                                                       // Around them.
  unsigned int above{0};                                                       // In the views above their horizon row, level flight's.
  unsigned int below{0};
  unsigned int brighter{0};                                                    // Changed pixels made brighter.
  long long warmth{0};                                                         // How much redder than blue the changed pixels became, in all.
};
changes compare(drawn const &a, drawn const &b, std::span<graphics::perspective_view const> const views) {
  changes result;
  for(unsigned int y{0}; y != 700; ++y) {
    for(unsigned int x{0}; x != 1280; ++x) {
      auto const &p{a.output.pixels[y * 1280 + x]};
      auto const &q{b.output.pixels[y * 1280 + x]};
      if(same_colour(p, q)) continue;
      if(!in_view(x, y)) {
        ++result.panel;
        continue;
      }
      ++result.view;
      if(brightness(q) > brightness(p)) ++result.brighter;
      result.warmth += (q.red - q.blue) - (p.red - p.blue);
      for(auto const &view : views) {
        if(static_cast<int>(x) < view.bounds.left || static_cast<int>(x) >= view.bounds.right || static_cast<int>(y) < view.bounds.top
           || static_cast<int>(y) >= view.bounds.bottom) continue;
        ++(y + 0.5 < view.centre_y ? result.above : result.below);
        break;
      }
    }
  }
  return result;
}

void scene_checks(corncob::gpu::world_renderer &gpu) {
  /// On the GPU, Morning's and Dusk's low suns warm the sky towards them and leave the panel alone; a
  /// high sun's sky is unchanged; night stays dark, its stars fainter; and a fade to black hides it all
  watching_backend backend{gpu};
  for(bool const glow : {false, true}) {
    auto const white_sands{world::load_theatre("white_sands")};
    for(auto const &eye : {final_approach, facing_sun(white_sands)}) {
      require(std::ranges::equal(render_with(white_sands, eye, &backend, false, true, glow).output.pixels, render_with(white_sands, eye, &backend, true, true, glow).output.pixels,
                                 same_colour),
              "time-of-day skies changed White Sands, whose sun is high");
    }
  }
  std::cout << "White Sands: time-of-day skies change nothing under a high sun\n";
  for(auto const name : {"morning", "dusk"}) {
    auto const theatre{world::load_theatre(name)};
    auto const eye{facing_sun(theatre)};
    auto const sunward{compare(render_with(theatre, eye, &backend, false), render_with(theatre, eye, &backend, true), backend.views)};
    auto const away{compare(render_with(theatre, facing_sun(theatre, true), &backend, false), render_with(theatre, facing_sun(theatre, true), &backend, true),
                            backend.views)};
    std::cout << name << " towards the sun: " << sunward.view << " view pixels change, " << sunward.above << " above the horizon, warmed by "
              << sunward.warmth / std::max(1u, sunward.view) << " levels on average; away from it: " << away.view << " change, warmed by "
              << away.warmth / std::max(1u, away.view) << '\n';
    require(sunward.panel == 0 && away.panel == 0, "time-of-day skies changed the cockpit panel");
    require(sunward.view > 50'000 && sunward.above > sunward.below, "a low sun did not warm the sky above the horizon");
    require(sunward.warmth > 0 && sunward.warmth > away.warmth, "a low sun did not warm the sky towards it the most");
    // Shown through the palette's effects, a fade to black hides them.
    graphics::camera dark{eye};
    dark.palette_brightness = 0;
    auto const faded{render_with(theatre, dark, &backend, true)};
    require(std::ranges::all_of(std::views::iota(0u, 1280u * 700u), [&](unsigned int const i){
      auto const &p{faded.output.pixels[i]};
      return !in_view(i % 1280, i / 1280) || (p.red == 0 && p.green == 0 && p.blue == 0);
    }), "a fade to black left time-of-day skies showing");
  }
  // By night nothing brightens but stars where none were, a pixel each; Midnight's own stars grow fainter.
  for(auto const name : {"other_worlds/midnight", "other_worlds/newatkin", "other_worlds/thin"}) {
    auto const theatre{world::load_theatre(name)};
    noting_backend noted;
    render_with(theatre, final_approach, &noted, true);
    for(bool const glow : {false, true}) {
      auto const night{compare(render_with(theatre, final_approach, &backend, false, true, glow), render_with(theatre, final_approach, &backend, true, true, glow),
                               backend.views)};
      std::cout << name << (glow ? " with glow" : "") << ": " << night.view << " view pixels change, " << night.brighter << " brighter\n";
      require(night.panel == 0 && night.below == 0, "time-of-day skies changed the night below the horizon or the panel");
      require(night.view <= noted.stars.size() && night.brighter <= (theatre.sky.stars ? 0u : noted.stars.size()), "time-of-day skies lit the night");
    }
  }
}

void drawing_checks(corncob::gpu::world_renderer &gpu) {
  /// Drawn straight from a recording: the sky around a low sun warms, and Morning's yellow sun's disc, drawn without haze,
  /// takes the sky's colour, while Dusk's red one keeps the original's; whatever is drawn over the sky, a wall or a hazed
  /// disc, keeps its own
  unsigned int constexpr width{200};
  unsigned int constexpr height{100};
  std::array<graphics::perspective_view, 2> const views{{{
    .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
    .focal_x{100},
    .focal_y{100},
    .centre_x{100},
    .centre_y{70},
    .rear{false},
  }, {
    .bounds{0, 0, 0, 0},
    .focal_x{100},
    .focal_y{100},
    .centre_x{100},
    .centre_y{70},
    .rear{true},
  }}};
  for(auto const name : {"dusk", "morning"}) {
    auto const theatre{world::load_theatre(name)};
    graphics::colour_table const palette{render::ega_palette};
    graphics::sky_frame const sky{
      .tones{graphics::theatre_sky_tones(theatre, palette)},
      .sun{0.99, 0, 0.14},
      .eye_height{10'000},
    };
    require(sky.tones.low > 0.5, "the sun is not low");
    // A wall at the left, a disc of the sun's colour drawn without haze straight ahead, and one with haze at the right.
    auto draw{[&](bool const skies){
      render::framebuffer output;
      output.width = width;
      output.height = height;
      output.pixels.assign(width * height, {});
      graphics::colour_target target{output, palette, graphics::palette_effect_tables([](graphics::colour_table &){}), false, graphics::theatre_haze(theatre, palette)};
      auto const colours{target.sky_colours(10'000, palette[2], !skies)};
      graphics::view_drawing drawing;
      drawing.begin(views);
      drawing.set_haze(false);
      drawing.in(views[0]).disc({1000, 0, 140}, 60, theatre.sky.sun_colour);
      drawing.set_haze(true);
      drawing.clear_depth_buffer();
      std::array const wall{graphics::view_point{1000, 900, 600}, graphics::view_point{1000, 500, 600}, graphics::view_point{1000, 500, -100},
                            graphics::view_point{1000, 900, -100}};
      drawing.in(views[0]).polygon(wall, 4);
      drawing.in(views[0]).disc({1000, -600, 140}, 60, theatre.sky.sun_colour);
      graphics::world_frame const frame{{width, height}, views, maths::make_rotation({}), palette, 0, &target, colours, nullptr, {}, {}, nullptr, {},
                                        skies ? &sky : nullptr};
      require(gpu.draw(frame, drawing, output), "the gpu renderer could not draw time-of-day skies");
      return output;
    }};
    auto const plain{draw(false)};
    auto const warmed{draw(true)};
    auto at{[&](render::framebuffer const &output, int const x, int const y){return output.pixels[static_cast<size_t>(y) * width + static_cast<unsigned int>(x)];}};
    // The sun's disc straight ahead lies at (100, 56), the wall spans x 10..50, the hazed disc lies at (160, 56).
    auto const sun_before{at(plain, 100, 56)};
    auto const sun_after{at(warmed, 100, 56)};
    std::cout << name << "'s sun disc " << sun_before << " becomes " << sun_after << "; the sky beside it " << at(plain, 100, 30) << " becomes " << at(warmed, 100, 30) << '\n';
    bool const red{name == std::string_view{"dusk"}};
    require(same_colour(sun_before, sun_after) == red, red ? "Dusk's red sun lost the original's colour" : "Morning's sun disc kept its colour");
    require(at(warmed, 100, 30).red - at(warmed, 100, 30).blue > at(plain, 100, 30).red - at(plain, 100, 30).blue, "the sky beside a low sun did not warm");
    for(int y{12}; y != 78; ++y) {
      for(int x{12}; x != 48; ++x) require(same_colour(at(plain, x, y), at(warmed, x, y)), "time-of-day skies changed a wall drawn over the sky");
    }
    require(!same_colour(at(plain, 30, 5), at(warmed, 30, 5)), "the sky above the wall did not warm");
    require(same_colour(at(plain, 160, 56), at(warmed, 160, 56)), "time-of-day skies changed a hazed disc");
  }
}

#endif // CORNCOB_HEADLESS_GPU

} // anonymous namespace

int main(int argc, char const *const argv[]) try {
  if(argc < 2) throw std::invalid_argument{"usage: time_of_day_checks settings SCRATCH|tones|cpu|gpu"};
  std::string_view const mode{argv[1]};
  if(mode == "settings") {
    if(argc != 3) throw std::invalid_argument{"usage: time_of_day_checks settings SCRATCH"};
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    settings_checks(scratch);
    std::filesystem::remove_all(scratch);
    std::cout << "Time-of-day sky settings checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "tones") {
    tone_checks();
    std::cout << "Time-of-day sky tone checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "cpu") {
    cpu_checks();
    std::cout << "Time-of-day sky cpu renderer checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode != "gpu") throw std::invalid_argument{"unknown mode"};
#ifdef CORNCOB_HEADLESS_GPU
  std::unique_ptr<corncob::gpu::gl_context> context;
  try {
    context = corncob::gpu::make_headless_context();
  } catch(std::exception const &error) {
    std::cout << "Skipped: no headless OpenGL 3.3 context: " << error.what() << '\n';
    return 77;
  }
  auto const gpu{std::make_unique<corncob::gpu::world_renderer>(*context)};
  std::cout << "GPU renderer: " << gpu->device() << '\n';
  drawing_checks(*gpu);
  scene_checks(*gpu);
  std::cout << "Time-of-day sky gpu renderer checks passed\n";
  return EXIT_SUCCESS;
#else
  std::cout << "Skipped: built without EGL\n";
  return 77;
#endif // CORNCOB_HEADLESS_GPU
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
