// Corncob Redux on the Nintendo 64: free flight in White Sands, drawn on the N64's graphics chips.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <malloc.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <libdragon.h>
#include "game/flight_scene.h"
#include "game/joystick.h"
#include "game/session.h"
#include "game/split_screen.h"
#include "game/two_players.h"
#include "graphics/chase_hud.h"
#include "graphics/scene.h"
#include "render/frame_timing.h"
#include "render/framebuffer.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "resources/geometry_bank.h"
#include "world/theatre_catalog.h"
#include "rdp_backend.h"

// The frame timer's clock. The C++ library's steady clock reads the time of day, which libdragon keeps to the second,
// so the link sends it here instead (--wrap), to the processor's tick counter.
extern "C" std::chrono::steady_clock::time_point __wrap__ZNSt6chrono3_V212steady_clock3nowEv() noexcept {
  return std::chrono::steady_clock::time_point{std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::microseconds{get_ticks_us()})};
}

namespace {

using namespace corncob;

#ifdef CORNCOB_N64_PROFILE
// A profile of the benchmark's flight over the airfield: every millisecond the timer's interrupt counts the address the
// game was interrupted at, with the return address it held, which for a function that calls nothing is its caller's. The
// counts go to the emulator's log when the benchmark ends, for tools to name from the ELF's symbols.
extern "C" uint32_t interrupt_exception_frame;
namespace profile {
struct entry {
  uint32_t address;
  uint32_t caller;
  uint32_t count;
};
bool volatile sampling{false};
std::array<entry, 32768> table{};
unsigned int samples{0};
unsigned int lost{0};
void sample(int) noexcept {
  if(!sampling || !interrupt_exception_frame) return;
  auto const *const regs{reinterpret_cast<reg_block_t const *>(interrupt_exception_frame + 32)};
  uint32_t const address{regs->epc};
  auto const caller{static_cast<uint32_t>(regs->ra)};
  ++samples;
  uint32_t const slot{((address >> 2) ^ (caller * 40503u)) * 2654435761u};
  for(unsigned int probe{0}; probe != table.size(); ++probe) {
    auto &item{table[(slot + probe) & (table.size() - 1)]};
    if(item.count == 0) {
      item = {address, caller, 1};
      return;
    }
    if(item.address == address && item.caller == caller) {
      ++item.count;
      return;
    }
  }
  ++lost;
}
void report() noexcept {
  debugf("Profile: %u samples, %u lost\n", samples, lost);
  for(auto const &item : table) {
    if(item.count) debugf("P %08lx %08lx %lu\n", static_cast<unsigned long>(item.address), static_cast<unsigned long>(item.caller), static_cast<unsigned long>(item.count));
  }
  debugf("Profile end\n");
}
} // namespace profile
#endif // CORNCOB_N64_PROFILE

unsigned int constexpr screen_width{320};
unsigned int constexpr screen_height{240};
char constexpr world_name[]{"white_sands"};

// libdragon's main thread has a stack of 64 KB, too little for a frame, so the game runs on a thread of its own with
// this much. Its untouched part keeps a pattern, so that the deepest the game has reached can be read.
int constexpr game_stack_bytes{256 * 1024};
int constexpr unmarked_stack_bytes{8 * 1024};                                  // Left unmarked at either end: the marking's own frame, and slack.
uint32_t constexpr stack_pattern{0x5ca1ab1e};
uintptr_t stack_top{0};
uintptr_t stack_marked{0};                                                    // The lowest address marked.

[[gnu::noinline]] void mark_stack() noexcept {
  int here;
  stack_top = reinterpret_cast<uintptr_t>(&here);
  stack_marked = stack_top - game_stack_bytes + unmarked_stack_bytes;
  for(uintptr_t address{stack_marked}; address < stack_top - unmarked_stack_bytes; address += 4) *reinterpret_cast<uint32_t volatile *>(address) = stack_pattern;
}

// The most of the game's stack used so far, in bytes, near enough: from the top of the stack to its deepest mark overwritten.
unsigned int stack_used() noexcept {
  uintptr_t address{stack_marked};
  while(address < stack_top - unmarked_stack_bytes && *reinterpret_cast<uint32_t volatile *>(address) == stack_pattern) address += 4;
  return static_cast<unsigned int>(stack_top - address);
}

double seconds_now() noexcept {
  return static_cast<double>(get_ticks_us()) / 1e6;
}

// The analog stick's reach: a stick reads up to about 85 each way, and 80 is a full deflection.
int16_t stick_axis(int const value) noexcept {
  return static_cast<int16_t>(std::clamp(value * 32'767 / 80, -32'767, 32'767));
}

// The controller in flight and on foot:
//   stick: pitch and roll (on foot: walk and turn)  A: throttle up (on foot: jump)  B: throttle down  Z: guns
//   R: missiles  L: wheel brakes  C left/right: rudder  C up: flaps  C down: cockpit or third person
//   D-pad: look around  Start: the pause menu
game::input_state controller_input(joypad_inputs_t const &pad, bool const walking) noexcept {
  game::input_state input;
  auto const &held{pad.btn};
  if(walking) {
    input.walk_forward = pad.stick_y > 24;
    input.walk_backward = pad.stick_y < -24;
    input.stick.roll = static_cast<int16_t>(game::joystick_axis(stick_axis(pad.stick_x)));
    input.jump = held.a;
  } else {
    input.stick.rudder = static_cast<int16_t>((held.c_left - held.c_right) * 512);
    input.stick.brakes = held.l;
    input.throttle_up = held.a;
    input.throttle_down = held.b;
    // Pulling the stick back, towards the player, raises the nose.
    game::apply_joystick(input, {.axes{stick_axis(pad.stick_x), stick_axis(-pad.stick_y)}}, false);
  }
  input.weapons.gun = held.z;
  input.weapons.missile = held.r;
  // Holding a direction looks that way, as the PC's Ctrl and an arrow key do.
  input.view = {
    .left{static_cast<bool>(held.d_left)},
    .right{static_cast<bool>(held.d_right)},
    .up{static_cast<bool>(held.d_up)},
    .down{static_cast<bool>(held.d_down)},
    .modifier{held.d_left || held.d_right || held.d_up || held.d_down},
  };
  return input;
}

// The controller is read at every vertical blank, many to a frame, and the buttons pressed are kept until the game takes
// them, so that a press between two frames isn't lost.
std::array<uint16_t volatile, 2> buttons_pressed{};

void read_controllers(void *) {
  joypad_poll();
  buttons_pressed[0] = buttons_pressed[0] | joypad_get_buttons_pressed(JOYPAD_PORT_1).raw;
  buttons_pressed[1] = buttons_pressed[1] | joypad_get_buttons_pressed(JOYPAD_PORT_2).raw;
}

struct controller {
  joypad_inputs_t pad;                                                         // As it is now.
  joypad_buttons_t pressed;                                                    // Since the last take.
};

// A player's controller: the first's is in the first port, and the second's in the second.
controller take_controller(unsigned int const player) noexcept {
  disable_interrupts();
  controller const taken{joypad_get_inputs(player == 0 ? JOYPAD_PORT_1 : JOYPAD_PORT_2), {.raw = buttons_pressed[player]}};
  buttons_pressed[player] = 0;
  enable_interrupts();
  return taken;
}

// The frame the CPU draws when the RDP can't, 16 bits a pixel, for the RDP to copy to the display's, centred. The RDP
// reads it after the CPU has moved on, so the CPU waits for it to be done with the last one first.
surface_t cpu_frame;

void present(render::framebuffer const &frame, unsigned int const shown_height) {
  if(!cpu_frame.buffer) cpu_frame = surface_alloc(FMT_RGBA16, screen_width, screen_height);
  rspq_wait();
  auto *const target{static_cast<uint16_t *>(cpu_frame.buffer)};
  unsigned int const stride{cpu_frame.stride / 2u};
  unsigned int const width{std::min<unsigned int>(frame.width, cpu_frame.width)};
  unsigned int const height{std::min<unsigned int>(frame.height, cpu_frame.height)};
  // Most neighbouring pixels share a colour, from the sixteen of the original's palette.
  uint32_t last_colour{0xffff'ffff};
  uint16_t last_pixel{0};
  for(unsigned int y{0}; y != height; ++y) {
    auto const *source{&frame.pixels[y * frame.width]};
    auto *row{target + y * stride};
    for(unsigned int x{0}; x != width; ++x) {
      auto const pixel{source[x]};
      uint32_t const colour{static_cast<uint32_t>(pixel.red) << 16 | static_cast<uint32_t>(pixel.green) << 8 | pixel.blue};
      if(colour != last_colour) {
        last_colour = colour;
        last_pixel = static_cast<uint16_t>((pixel.red >> 3) << 11 | (pixel.green >> 3) << 6 | (pixel.blue >> 3) << 1 | 1);
      }
      row[x] = last_pixel;
    }
  }
  data_cache_hit_writeback(cpu_frame.buffer, cpu_frame.stride * cpu_frame.height);
  // A view's drawing may have left the scissor on its own rectangle.
  rdpq_set_scissor(0, 0, screen_width, shown_height);
  rdpq_set_mode_copy(false);
  rdpq_tex_blit(&cpu_frame, static_cast<float>((screen_width - width) / 2), static_cast<float>((shown_height - std::min(height, shown_height)) / 2), nullptr);
}

// Lines of text, drawn by the CPU in libdragon's 8x8 font on black, each into a small picture of its own that the RDP lays
// over the frame. The pictures stay until the RDP may have drawn them. A line at the same place as in the frames before,
// such as the frame rate, is drawn again only when it changes, into the next of pictures of its own.
class overlay {
private:
  static size_t constexpr room{48 * 1024};                                     // Pixels of text a frame.
  static unsigned int constexpr in_flight{corncob::n64::rdp_backend::frames_in_flight};
  std::array<uint16_t *, in_flight> pools{};
  unsigned int slot{0};
  size_t used{0};
  unsigned int frame{0};
  // A line kept at its place, in pictures of up to kept_width pixels across, taken in turns: one is reused only after
  // the line has changed as many times as there are frames in flight, or gone unused that long.
  static size_t constexpr kept_width{320};
  struct kept_line {
    int x{0};
    int y{0};
    std::string text;
    uint32_t colour{0};
    size_t width{0};
    unsigned int last_frame{0};
    unsigned int latest{0};
    std::array<uint16_t *, in_flight> pictures{};
  };
  std::array<kept_line, 4> kept;

  static void draw(uint16_t *const pixels, size_t const width, std::string const &line, uint32_t const colour) {
    std::fill_n(pixels, width * 8, uint16_t{0});
    surface_t picture{surface_make(pixels, FMT_RGBA16, static_cast<uint32_t>(width), 8, static_cast<uint32_t>(width * 2))};
    graphics_set_color(colour, graphics_make_color(0, 0, 0, 255));
    graphics_draw_text(&picture, 0, 0, line.c_str());
    data_cache_hit_writeback(pixels, width * 8 * sizeof(uint16_t));
  }
  static void show(uint16_t *const pixels, size_t const width, int const x, int const y) {
    surface_t picture{surface_make(pixels, FMT_RGBA16, static_cast<uint32_t>(width), 8, static_cast<uint32_t>(width * 2))};
    rdpq_set_mode_copy(true);
    rdpq_tex_blit(&picture, static_cast<float>(x), static_cast<float>(y), nullptr);
  }
  // The line kept at a place, or one to keep it in, unused for as long as frames are in flight; none if all are in use.
  kept_line *keeping(int const x, int const y) {
    kept_line *free{nullptr};
    for(auto &line : kept) {
      if(line.pictures[0] && line.x == x && line.y == y) return &line;
      if(!free && (!line.pictures[0] || frame - line.last_frame >= in_flight)) free = &line;
    }
    if(!free) return nullptr;
    if(!free->pictures[0]) {
      for(auto &picture : free->pictures) picture = static_cast<uint16_t *>(memalign(16, kept_width * 8 * sizeof(uint16_t)));
    }
    free->x = x;
    free->y = y;
    free->text.clear();
    return free;
  }

public:
  overlay() {
    for(auto &pool : pools) pool = static_cast<uint16_t *>(memalign(16, room * sizeof(uint16_t)));
  }
  void begin_frame() noexcept {
    slot = (slot + 1) % pools.size();
    used = 0;
    ++frame;
  }
  void text(int const x, int const y, std::string const &line, uint32_t const colour = graphics_make_color(255, 255, 85, 255)) {
    // Four pixels to eight bytes, as the RDP loads rows.
    size_t const width{(line.size() * 8 + 3) & ~size_t{3}};
    if(line.empty()) return;
    if(kept_line *const keep{width <= kept_width ? keeping(x, y) : nullptr}) {
      keep->last_frame = frame;
      if(keep->text.empty() || keep->text != line || keep->colour != colour) {
        keep->latest = (keep->latest + 1) % in_flight;
        keep->text = line;
        keep->colour = colour;
        keep->width = width;
        draw(keep->pictures[keep->latest], width, line, colour);
      }
      show(keep->pictures[keep->latest], keep->width, x, y);
      return;
    }
    if(used + width * 8 > room) return;
    auto *const pixels{pools[slot] + used};
    used += width * 8;
    draw(pixels, width, line, colour);
    show(pixels, width, x, y);
  }
  static void box(int const x, int const y, int const width, int const height, color_t const colour) {
    rdpq_set_mode_fill(colour);
    rdpq_fill_rectangle(x, y, x + width, y + height);
  }
};

#ifdef CORNCOB_N64_STILLS
// Writes a frame to the emulator's log, a row of 16-bit pixels in hex to a line, for a still of exactly what it holds.
void dump(surface_t const &surface) {
  std::string line;
  for(unsigned int y{0}; y != surface.height; ++y) {
    auto const *const row{reinterpret_cast<uint16_t const *>(UncachedAddr(static_cast<uint8_t const *>(surface.buffer) + y * surface.stride))};
    line = "Pixels " + std::to_string(y) + " ";
    for(unsigned int x{0}; x != surface.width; ++x) {
      std::array<char, 5> hex;
      std::snprintf(hex.data(), hex.size(), "%04x", row[x]);
      line += hex.data();
    }
    debugf("%s\n", line.c_str());
  }
}
#endif // CORNCOB_N64_STILLS

// How long, in all, the RDP has gone on drawing frames after the CPU sent the last of each, and how many frames: added up
// in the RDP's interrupt.
uint64_t volatile rdp_lag_us{0};
uint32_t volatile rdp_frames{0};

void rdp_finished(void *const sent) {
  rdp_lag_us += static_cast<uint32_t>(get_ticks_us()) - static_cast<uint32_t>(reinterpret_cast<uintptr_t>(sent));
  rdp_frames += 1;
}

std::string memory_line() {
  heap_stats_t heap;
  sys_get_heap_stats(&heap);
  return std::to_string(get_memory_size() >> 20) + " MB: heap " + std::to_string(heap.used / 1024) + "/"
    + std::to_string(heap.total / 1024) + " KB, stack " + std::to_string(stack_used() / 1024) + " KB";
}

std::string fixed(double const value, int const decimals = 1) {
  std::array<char, 32> buffer;
  std::snprintf(buffer.data(), buffer.size(), "%.*f", decimals, value);
  return buffer.data();
}

// The benchmark's flights for two players: level over the airfield from its two ends, each seeing the other come, and both
// firing, as people do or all the time.
enum class firing {bursts, always};
class crossing {
private:
  static game::flight_scene constexpr first_scene{.hold_height{30}};
  static game::flight_scene constexpr second_scene{.hold_height{40}};
  std::array<game::approach_pilot, 2> pilots{game::approach_pilot{first_scene}, game::approach_pilot{second_scene}};
  firing mode;
  double flown{0};

public:
  static double constexpr duration{22};

  crossing(game::session &game, firing const mode) : mode{mode} {
    auto const &start{game.world().start};
    for(unsigned int const player : {1u, 0u}) {
      game.select(player);
      game.begin_scripted_flight({start.x + (player == 0 ? -10'000 : 310'000), start.y + (player == 0 ? -6000 : -10'000), player == 0 ? 3000 : 4000},
                                 {.heading{static_cast<maths::angle>(player == 0 ? 0 : 32'768)}}, 5200, 100, false, 7, false);
      if(game.cockpit_shown()) game.press(game::action::toggle_cockpit);         // As in a match.
    }
  }
  void advance(game::session &game, double const seconds) {
    if(seconds <= 0) return;
    // each frame's time at once, as players' own flights take it; in bursts, two seconds of guns in every five, and a
    // missile every three from each, its trigger held until it leaves
    auto const missiles_due{2 * (static_cast<unsigned int>(flown / 3) + 1)};
    game::weapon_controls const weapons{.gun{mode == firing::always || std::fmod(flown, 5.0) < 2}, .missile{mode == firing::always || game.sounds().missiles < missiles_due}};
    game.select(1);
    game.set_second_input({.stick{pilots[1](game, 1 / seconds)}, .weapons{weapons}});
    game.select(0);
    game.advance_time({.stick{pilots[0](game, 1 / seconds)}, .weapons{weapons}}, seconds);
    flown += seconds;
  }
  bool finished() const noexcept {return flown >= duration;}
};

// One flight: its session, its renderer and, while the benchmark flies it, its scripted pilot.
struct flight {
  std::unique_ptr<game::session> game;
  std::array<std::unique_ptr<graphics::scene_renderer>, 2> renderers;          // One for each player's view.
  std::unique_ptr<game::scripted_flight> scripted;
  std::unique_ptr<crossing> crossed;                                           // The same for two players.

  bool two_players() const noexcept {return game && game->two_players();}
};

graphics::scene_settings view_settings(unsigned int const height) {
  graphics::scene_settings settings;
  settings.resolution = {screen_width, height};
  settings.render_threads = 1;
  // The RDP draws the 3D views, through the renderer's backend, as the PC's GPU renderer does.
  settings.renderer = graphics::renderer_kind::gpu;
  // The original's ground dots, an eighth of what the PC draws by default.
  settings.ground_points = graphics::scene_settings::original_ground_points;
  if(height < screen_height) {
    // Half as many in half the screen, and none beyond 64 times the observer's height, two pixels or so below the horizon
    // there: five of the seven doublings of distance the others reach over, so five sevenths of the dots.
    settings.ground_points = graphics::scene_settings::original_ground_points / 2 * 5 / 7;
    settings.ground_range = 2;
    settings.simple_models = 8;
  }
  return settings;
}

std::unique_ptr<graphics::scene_renderer> make_renderer(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, graphics::world_backend &backend,
                                                        game::session &game, unsigned int const height) {
  auto made{std::make_unique<graphics::scene_renderer>(geometry, cockpit, render::video_mode::ega_low)};
  made->configure(view_settings(height));
  made->attach(&backend);
  made->finish_on_gpu(true);
  made->initialise(game.camera().position, game.random_stream());
  return made;
}

flight start_flight(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, graphics::world_backend &backend,
                    game::flight_scene const *const scene = nullptr) {
  flight made;
  // White Sands' pilot starts on foot, where the only aircraft is the experimental one, which the game doesn't put the pilot
  // in. A free flight here starts as the PC's does when the pilot takes a reserve aircraft: in it, on the runway at the start.
  made.game = std::make_unique<game::session>(geometry, world::load_theatre(scene ? scene->world : world_name), !scene);
  // A new pilot's flight model on the PC; a scripted flight keeps the default one, as the PC's do.
  if(!scene) made.game->set_beginner_flight(true);
  if(scene) {
    made.scripted = std::make_unique<game::scripted_flight>(*scene);
    made.scripted->start(*made.game);
  }
  made.renderers[0] = make_renderer(geometry, cockpit, backend, *made.game, screen_height);
  return made;
}

// A dogfight for two over White Sands, one view above the other, or the benchmark's crossing.
flight start_two_players(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, graphics::world_backend &backend, std::optional<firing> const crossed) {
  flight made;
  made.game = std::make_unique<game::session>(geometry, world::load_theatre(game::two_player_world));
  made.game->set_beginner_flight(true);
  game::begin_two_players(*made.game);
  if(crossed) made.crossed = std::make_unique<crossing>(*made.game, *crossed);
  for(auto &renderer : made.renderers) renderer = make_renderer(geometry, cockpit, backend, *made.game, screen_height / 2);
  return made;
}

// A player's readings in the 40 characters the screen has across, after the wins, theirs first.
std::string short_flight_line(game::session const &game) {
  std::string wins;
  if(auto const *const match{game.contest()}) {
    unsigned int const player{game.selected_player()};
    wins = std::to_string(match->wins(player)) + "-" + std::to_string(match->wins(1 - player));
    if(match->over()) return (match->winner() == player ? "You win " : "You lose ") + wins + "  Start: again  B: leave";
    wins += " ";
    if(game.lost_aircraft()) return wins + "Aircraft lost";
  }
  if(game.player() != game::player_mode::in_aircraft) return wins + "Aircraft lost";
  auto const readings{graphics::read_hud(game.craft())};
  return wins + std::to_string(std::lround(readings.airspeed)) + " mph " + std::to_string(std::lround(readings.altitude)) + " ft T" + std::to_string(game.craft().throttle / 2)
    + " D" + std::to_string(game.aircraft_damage().total) + "/" + std::to_string(game::dogfight::fatal_damage)
    + (game.craft().stalled && !game.craft().on_ground ? " STALL" : "");
}

// The benchmark's stages, each timed by itself, and what each found.
struct stage_result {
  char const *name;
  char const *key;                                                             // Its name in the results' lines for a program to read.
  std::vector<render::frame_record> frames;
  double slowest_second{0};                                                    // Frames per second in its slowest whole second.
  unsigned int busiest_polygons{0};
  unsigned int polygons{0};                                                    // Summed over its frames.
  // How long the RDP went on drawing after the CPU sent the last of each frame, in all, over how many frames.
  uint64_t rdp_lag_us{0};
  uint32_t rdp_frames{0};
  double rdp_lag() const noexcept {return rdp_frames ? rdp_lag_us / 1000.0 / rdp_frames : 0;}
};

// The RDP's lag so far: in all, and the frames.
std::pair<uint64_t, uint32_t> rdp_lag_so_far() noexcept {
  disable_interrupts();
  std::pair<uint64_t, uint32_t> const taken{rdp_lag_us, rdp_frames};
  enable_interrupts();
  return taken;
}

class benchmark {
private:
  enum class stage {runway, airfield, two_players, two_players_firing, done};
  stage current{stage::done};
  double stage_start{0};
  std::array<stage_result, 4> results{{{.name{"Runway"}, .key{"runway"}}, {.name{"Airfield"}, .key{"airfield"}},
                                       {.name{"Two players"}, .key{"two_players"}}, {.name{"Two, all firing"}, .key{"two_players_firing"}}}};
  unsigned int second_frames{0};
  double second_start{0};
  uint64_t lag_start{0};
  uint32_t lagged_start{0};
  unsigned int stage_frames{0};                                                // Frames drawn in the stage so far.

public:
  static double constexpr runway_seconds{12};
  static double constexpr warm_up{2};

  bool running() const noexcept {return current != stage::done;}
  bool flying_scene() const noexcept {return current == stage::airfield;}
  // How two players fire, in a stage of theirs.
  std::optional<firing> two_players() const noexcept {
    if(current == stage::two_players) return firing::bursts;
    if(current == stage::two_players_firing) return firing::always;
    return std::nullopt;
  }
  unsigned int frame_in_stage() const noexcept {return stage_frames;}
  std::span<stage_result const> outcome() const noexcept {return results;}
  void begin(double const now) noexcept {
    current = stage::runway;
    stage_start = second_start = now;
    second_frames = 0;
    stage_frames = 0;
    for(auto &result : results) result = {.name{result.name}, .key{result.key}};
  }
  // Starts timing a stage from now, once its flight is ready.
  void stage_ready(double const now) noexcept {
    stage_start = second_start = now;
    second_frames = 0;
    stage_frames = 0;
  }
  // Records a frame drawn; true when the stage is over and the next must begin.
  bool record(render::frame_record const &frame, unsigned int const polygons, double const now, bool const scene_finished) {
    auto &result{results[static_cast<unsigned int>(current)]};
    ++stage_frames;
    auto const [lag, lagged]{rdp_lag_so_far()};
    if(now - stage_start >= warm_up) {
      if(result.frames.empty()) {
        lag_start = lag;
        lagged_start = lagged;
      }
      result.rdp_lag_us = lag - lag_start;
      result.rdp_frames = lagged - lagged_start;
      result.frames.push_back(frame);
      result.polygons += polygons;
      result.busiest_polygons = std::max(result.busiest_polygons, polygons);
      ++second_frames;
      if(now - second_start >= 1.0) {
        double const rate{second_frames / (now - second_start)};
        if(result.slowest_second == 0 || rate < result.slowest_second) result.slowest_second = rate;
        second_frames = 0;
        second_start = now;
      }
    } else {
      second_start = now;
      second_frames = 0;
    }
    bool const over{current == stage::runway ? now - stage_start >= runway_seconds : scene_finished};
    if(over) {
      current = static_cast<stage>(static_cast<unsigned int>(current) + 1);
      stage_start = second_start = now;
      second_frames = 0;
    }
    return over;
  }
};

// A stage's results as the results screen shows them, 39 characters a line at most, to fit the screen's 320 pixels.
std::array<std::string, 4> summary_lines(stage_result const &result) {
  auto const summary{render::summarise(result.frames, 0)};
  auto const part{[&](render::frame_part const which){return fixed(summary.parts[static_cast<std::size_t>(which)], 0);}};
  using enum render::frame_part;
  return {
    std::string{result.name} + ": " + fixed(summary.mean > 0 ? 1000 / summary.mean : 0) + " fps, slowest " + fixed(result.slowest_second),
    "  polygons: mean " + std::to_string(result.frames.empty() ? 0u : result.polygons / static_cast<unsigned int>(result.frames.size()))
      + ", busiest " + std::to_string(result.busiest_polygons),
    "  ms: sim " + part(simulation) + " scene " + part(scene) + " draw " + part(draw),
    "      pit " + part(cockpit) + " end " + part(readback) + " wait " + part(swap) + " rdp " + fixed(result.rdp_lag(), 0),
  };
}

void report(std::span<stage_result const> results) {
  debugf("Corncob N64 benchmark, %s\n", memory_line().c_str());
  for(auto const &result : results) {
    auto const summary{render::summarise(result.frames, 0)};
    debugf("%s: %u frames, mean %.2f ms (%.2f fps), 1%% low %.2f ms, worst %.2f ms, slowest second %.2f fps, polygons mean %u max %u\n",
           result.name, static_cast<unsigned int>(summary.frames), summary.mean, summary.mean > 0 ? 1000 / summary.mean : 0, summary.low_1, summary.worst,
           result.slowest_second, result.frames.empty() ? 0u : result.polygons / static_cast<unsigned int>(result.frames.size()), result.busiest_polygons);
    debugf("  mean parts (ms):");
    for(std::size_t part{0}; part != render::frame_part_count; ++part) {
      if(summary.parts[part] > 0.005) debugf(" %s %.2f", std::string{render::frame_part_names[part]}.c_str(), summary.parts[part]);
    }
    debugf("\n  the RDP finished each frame %.2f ms after the CPU sent the last of it, on average\n", result.rdp_lag());
  }
  // The same for a program reading the log over a flash cartridge's USB, without the screen: a line for each stage, each
  // figure as name=value, every part's milliseconds among them, between a first and a last line.
  debugf("BENCH begin stages=%u\n", static_cast<unsigned int>(results.size()));
  for(auto const &result : results) {
    auto const summary{render::summarise(result.frames, 0)};
    debugf("BENCH stage=%s frames=%u mean_ms=%.2f fps=%.2f low1_ms=%.2f worst_ms=%.2f slowest_second_fps=%.2f polygons_mean=%u polygons_max=%u"
           " rdp_lag_ms=%.2f", result.key, static_cast<unsigned int>(summary.frames), summary.mean, summary.mean > 0 ? 1000 / summary.mean : 0,
           summary.low_1, summary.worst, result.slowest_second,
           result.frames.empty() ? 0u : result.polygons / static_cast<unsigned int>(result.frames.size()), result.busiest_polygons, result.rdp_lag());
    for(std::size_t part{0}; part != render::frame_part_count; ++part) {
      debugf(" %s_ms=%.2f", std::string{render::frame_part_names[part]}.c_str(), summary.parts[part]);
    }
    debugf("\n");
  }
  debugf("BENCH end\n");
}

int run() {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const *const landing{game::find_flight_scene("white-sands-landing")};
  assertf(landing, "No white-sands-landing scene");

  // The RDP's Z-buffer, the frame's size, and what it draws with.
  surface_t depth{surface_alloc(FMT_RGBA16, screen_width, screen_height)};
  corncob::n64::rdp_backend backend{depth};
  // Two players' views take turns with half of it, the RDP drawing one after the other.
  surface_t half_depth{surface_make_sub(&depth, 0, 0, screen_width, screen_height / 2)};
  corncob::n64::rdp_backend half_backend{half_depth};
  bool reported_failure{false};
  overlay text;
  surface_t const *last_shown{nullptr};

  auto current{start_flight(geometry, cockpit, backend)};
  debugf("Flight started: %s\n", memory_line().c_str());
  // Black until the first frame is drawn, which a pause pressed while the ROM starts can put off.
  render::framebuffer frame{.width{screen_width}, .height{screen_height}, .pixels = std::vector<render::rgba_pixel>(screen_width * screen_height)};
  render::frame_timer timer;
  render::active_frame_timer = &timer;
  benchmark bench;
  bool showing_results{false};
  bool show_rate{true};
  bool paused{false};
  unsigned int menu_choice{0};
  std::array<char const *, 5> constexpr menu{"Resume", "Fly again", "Two players", "Frame rate", "Benchmark"};
  // Whether port 2 has a controller to fly with: a mouse has neither Start nor the triggers.
  auto constexpr second_pad{[]{
    auto const style{joypad_get_style(JOYPAD_PORT_2)};
    return style == JOYPAD_STYLE_N64 || style == JOYPAD_STYLE_GCN;
  }};
  // A new flight takes the last one's place, which goes first: there isn't the memory for both. It may have frames still
  // queued for the RSP, which reads model corners its scene keeps.
  auto start{[&](unsigned int const players, game::flight_scene const *const scene = nullptr, std::optional<firing> const crossed = std::nullopt){
    rspq_wait();
    current = {};
    current = players == 2 ? start_two_players(geometry, cockpit, half_backend, crossed) : start_flight(geometry, cockpit, backend, scene);
    debugf("Flight started: %s\n", memory_line().c_str());
  }};
  // The frame rate shown: frames counted over the last half second.
  unsigned int rate_frames{0};
  double rate_start{seconds_now()};
  double shown_rate{0};
  double shown_milliseconds{0};
  unsigned int last_polygons{0};
#ifdef CORNCOB_N64_BENCHMARK
  // A benchmark ROM flies the benchmark as soon as it starts.
  bench.begin(seconds_now());
#endif // CORNCOB_N64_BENCHMARK
#ifdef CORNCOB_N64_STILLS
  double flight_now{0.0};                                                     // The flight's own clock, an eighth of a second a frame.
#else
  double previous_now{seconds_now()};
#endif // CORNCOB_N64_STILLS
#ifdef CORNCOB_N64_PROFILE
  timer_init();
  new_timer(TICKS_FROM_MS(1), TF_CONTINUOUS, profile::sample);
#endif // CORNCOB_N64_PROFILE

  for(;;) {
    timer.begin();
#ifdef CORNCOB_N64_PROFILE
    profile::sampling = bench.flying_scene() || bench.two_players().has_value();
#endif // CORNCOB_N64_PROFILE
    std::array<controller, 2> const controllers{take_controller(0), take_controller(1)};
    // Either of two players works the menu.
    joypad_buttons_t const pressed{.raw = static_cast<uint16_t>(controllers[0].pressed.raw | (current.two_players() ? controllers[1].pressed.raw : 0))};
    auto &game{*current.game};
    bool const benchmarking{bench.running()};
    // A press that works the menu or the results, or starts a flight afresh, doesn't reach the flight it leads to.
    bool held{paused || showing_results};
    if(showing_results) {
      // The benchmark's results stay up until Start.
      if(pressed.start) {
        showing_results = false;
        start(1);
      }
    } else if(paused) {
      if(pressed.d_up) menu_choice = (menu_choice + static_cast<unsigned int>(menu.size()) - 1) % static_cast<unsigned int>(menu.size());
      if(pressed.d_down) menu_choice = (menu_choice + 1) % static_cast<unsigned int>(menu.size());
      if(pressed.start || pressed.b) paused = false;
      if(pressed.a && (menu_choice != 2 || current.two_players() || second_pad())) {
        paused = false;
        if(menu_choice == 1) start(current.two_players() ? 2 : 1);
        if(menu_choice == 2) start(current.two_players() ? 1 : 2);
        if(menu_choice == 3) show_rate = !show_rate;
        if(menu_choice == 4) {
          start(1);
          bench.begin(seconds_now());
        }
      }
      if(!paused) current.game->suspend_clock();
    } else if(!benchmarking && game.contest() && game.contest()->over()) {
      // The match won, the game stands still until another begins or the players leave.
      held = pressed.start || pressed.b;
      if(pressed.start) {
        game.press(game::action::pause);
      } else if(pressed.b) {
        start(1);
      }
    } else if(!benchmarking && pressed.start) {
      if(game.finished()) {
        start(current.two_players() ? 2 : 1);
        held = true;
      } else {
        paused = true;
        menu_choice = 0;
      }
    }
    auto &flying{*current.game};
    game::input_state input;
    game::input_state second_input;
    if(!held && !paused && !benchmarking) {
      auto control{[&](controller const &held_now){
        bool const walking{flying.player() == game::player_mode::on_foot && !flying.remote_control()};
        if(held_now.pressed.c_up) flying.press(game::action::toggle_flaps);
        if(held_now.pressed.c_down) {
          flying.press(flying.chasing() ? game::action::first_person : game::action::third_person);
          if(current.two_players() && flying.cockpit_shown() && !flying.chasing()) flying.press(game::action::toggle_cockpit);
        }
        return controller_input(held_now.pad, walking);
      }};
      input = control(controllers[0]);
      if(current.two_players()) {
        flying.select(1);
        second_input = control(controllers[1]);
        flying.select(0);
      }
    }
    if(current.two_players()) flying.set_second_input(second_input);
    render::mark_frame(render::frame_part::input);
#ifdef CORNCOB_N64_STILLS
    // A still is of the same moment however fast the frames come: each moves the flight on by a tenth of a second. The
    // free flight's clock moves on by an eighth, which adds without rounding, and the game takes at most 0.1 s of it
    // (none on its first frame, which starts the game's clock).
    double const elapsed{0.1};
    flight_now += 0.125;
#else
    double const now{seconds_now()};
    double const elapsed{std::min(now - previous_now, 0.1)};
    double const flight_now{now};
    previous_now = now;
#endif // CORNCOB_N64_STILLS
    if(!paused && !showing_results) {
      if(current.scripted) {
        current.scripted->advance(flying, elapsed);
        input = {.stick{current.scripted->stick()}};
      } else if(current.crossed) {
        current.crossed->advance(flying, elapsed);
      } else {
        flying.update_frame(flight_now, input);
      }
    }
    render::mark_frame(render::frame_part::simulation);
    surface_t *const surface{display_get()};
    render::mark_frame(render::frame_part::swap);
    rdpq_attach(surface, &depth);
    text.begin_frame();
    std::array<std::string, 2> readings;                                       // Each of two players', on their own half.
    if(showing_results) {
      overlay::box(0, 0, screen_width, screen_height, RGBA32(0, 0, 0, 255));
      text.text(8, 8, "Corncob Redux N64 benchmark");
      text.text(8, 20, memory_line());
      int y{34};
      for(auto const &result : bench.outcome()) {
        for(auto const &line : summary_lines(result)) {
          text.text(8, y, line);
          y += 10;
        }
        y += 5;
      }
      text.text(8, 220, "Start: fly");
    } else if(paused) {
      // Paused, the last frame stays as it was drawn, and the renderer too. (The PC draws a paused frame with preview, which
      // makes buffers of its own, more than the Expansion Pak has room for beside the flight's.)
      if(last_shown) {
        rdpq_set_mode_copy(false);
        rdpq_tex_blit(last_shown, 0, 0, nullptr);
      } else {
        overlay::box(0, 0, screen_width, screen_height, RGBA32(0, 0, 0, 255));
      }
    } else {
      // The RDP draws the frame, unless it can't: the CPU draws it then, and every frame after it, and the RDP copies it.
      auto draw{[&](corncob::n64::rdp_backend &drawer, game::input_state const &controls){
        auto &renderer{*current.renderers[flying.selected_player()]};
        auto const observer{flying.render_camera()};
        auto const telemetry{game::flight_readings(flying, controls.stick)};
        auto const *const panel{flying.player() == game::player_mode::in_aircraft ? &telemetry : nullptr};
        drawer.settle();
        if(!drawer.finishes_frames()) {
          last_polygons += renderer.render(flying.world(), observer, flying.frame_number(), telemetry.timer, flying.random_stream(), frame, panel).polygons;
          return false;
        }
        bool const kept{renderer.render_kept(flying.world(), observer, flying.frame_number(), telemetry.timer, flying.random_stream(), frame, panel)};
        if(kept) last_polygons += drawer.polygons();
        return kept;
      }};
      auto show{[&](corncob::n64::rdp_backend const &drawer){
        if(!drawer.failure().empty() && !reported_failure) {
          debugf("The RDP stopped drawing: %s\n", drawer.failure().c_str());
          reported_failure = true;
        }
        present(frame, current.two_players() ? screen_height / 2 : screen_height);
      }};
      last_polygons = 0;
      if(current.two_players()) {
        // Each view is drawn into its own half of the screen, as a screen of that size.
        rdpq_detach();
        for(unsigned int player{0}; player != 2; ++player) {
          unsigned int const top{player * screen_height / 2};
          auto half{surface_make_sub(surface, 0, top, screen_width, screen_height / 2)};
          rdpq_attach(&half, &half_depth);
          flying.select(player);
          if(!draw(half_backend, player == 0 ? input : second_input)) show(half_backend);
          readings[player] = short_flight_line(flying);
          rdpq_detach();
        }
        flying.select(0);
        rdpq_attach(surface, &depth);
      } else if(!draw(backend, input)) {
        show(backend);
      }
    }
    render::mark_frame(render::frame_part::copy);
    if(!showing_results && !paused) {
      if(current.two_players()) {
        for(unsigned int player{0}; player != 2; ++player) text.text(4, 4 + static_cast<int>(player * screen_height / 2), readings[player]);
        overlay::box(0, screen_height / 2 - 1, screen_width, 2, RGBA32(0, 0, 0, 255));
      }
      if(show_rate || benchmarking) {
        text.text(4, current.two_players() ? 228 : 4, fixed(shown_rate) + " fps " + fixed(shown_milliseconds, 0) + " ms" + (benchmarking ? "  benchmark" : ""));
      }
      // The PC's notices name its keys after a dash, which the N64 leaves off.
      if(auto const message{flying.message().substr(0, flying.message().find(" - "))}; !message.empty() && !current.two_players()) {
        text.text(4, 16, message, graphics_make_color(255, 255, 255, 255));
      }
      if(flying.finished() && !benchmarking) text.text(92, 60, "Start: fly again");
    }
    // Paused, the frame shown keeps the text it was drawn with, which isn't drawn over it again; only the menu is.
    if(paused) {
      overlay::box(84, 40, 152, 16 + 12 * static_cast<int>(menu.size()), RGBA32(0, 0, 0, 255));
      for(unsigned int item{0}; item != menu.size(); ++item) {
        std::string line{item == menu_choice ? "> " : "  "};
        line += item != 2 ? menu[item] : current.two_players() ? "One player" : second_pad() ? menu[item] : "Plug in pad 2";
        if(item == 3) line += show_rate ? ": on" : ": off";
        text.text(92, 48 + 12 * static_cast<int>(item), line, item == menu_choice ? graphics_make_color(255, 255, 85, 255) : graphics_make_color(255, 255, 255, 255));
      }
    }
    render::mark_frame(render::frame_part::overlay);
    // The RDP says when it has drawn the frame, how long after the CPU sent the last of it.
    rdpq_sync_full(rdp_finished, reinterpret_cast<void *>(static_cast<uintptr_t>(get_ticks_us())));
    rdpq_detach_show();
    last_shown = surface;
    auto const record{timer.end()};
    double const shown{seconds_now()};
    // The menu's and the results' loops aren't counted: the count starts afresh when the flight goes on.
    if(paused || showing_results) {
      rate_frames = 0;
      rate_start = shown;
    } else if(++rate_frames; shown - rate_start >= 0.5) {
      shown_rate = rate_frames / (shown - rate_start);
      shown_milliseconds = (shown - rate_start) * 1000 / rate_frames;
      rate_frames = 0;
      rate_start = shown;
    }
    if(benchmarking && !showing_results) {
#ifdef CORNCOB_N64_STILLS
      // A stills ROM writes these frames of the benchmark to the emulator's log: each frame moves its flight on by the same
      // tenth of a second however fast the ROM runs (but for the free flight's first, which starts the game's clock), so the
      // same frame shows the same view whatever draws it, though a stage that ends after so many seconds may still end at
      // another frame.
      unsigned int const shown_frame{bench.frame_in_stage() + 1};
      std::string const flown{bench.flying_scene() ? "airfield" : bench.two_players() == firing::bursts ? "two players" : bench.two_players() ? "two players firing" : "runway"};
      debugf("%s frame %u: %u polygons\n", flown.c_str(), shown_frame, last_polygons);
      std::array<unsigned int, 1> constexpr runway_stills{15};
      std::array<unsigned int, 8> constexpr airfield_stills{40, 80, 120, 160, 200, 240, 280, 300};
      std::array<unsigned int, 4> constexpr two_player_stills{40, 100, 120, 200};
      if(bench.flying_scene() ? std::ranges::contains(airfield_stills, shown_frame) : std::ranges::contains(bench.two_players() ? std::span<unsigned int const>{two_player_stills} : runway_stills, shown_frame)) {
        rspq_wait();
        debugf("Still: %s frame %u\n", flown.c_str(), shown_frame);
        dump(*surface);
      }
#endif // CORNCOB_N64_STILLS
      bool const scene_finished{(current.scripted && current.scripted->finished()) || (current.crossed && current.crossed->finished())};
      if(bench.record(record, last_polygons, shown, scene_finished)) {
        if(bench.flying_scene()) {
          start(1, landing);
          bench.stage_ready(seconds_now());
        } else if(bench.two_players()) {
          start(2, nullptr, bench.two_players());
          bench.stage_ready(seconds_now());
        } else {
          report(bench.outcome());
#ifdef CORNCOB_N64_PROFILE
          profile::sampling = false;
          profile::report();
#endif // CORNCOB_N64_PROFILE
          showing_results = true;
        }
      }
    }
  }
}

} // anonymous namespace

int main() {
  debug_init_isviewer();
  debug_init_usblog();
  int const filesystem{dfs_init(DFS_DEFAULT_LOCATION)};
  assertf(filesystem == DFS_ESUCCESS, "The cartridge's file system cannot be read (%d)", filesystem);
  display_init(RESOLUTION_320x240, DEPTH_16_BPP, 3, GAMMA_NONE, FILTERS_RESAMPLE);
  rdpq_init();
  joypad_init();
  vi_install_vblank_handler(read_controllers, nullptr);
  if(!is_memory_expanded()) {
    // The renderer's frame buffers need more than the 4 MB a console has without the Expansion Pak: see README.md.
    surface_t *const surface{display_get()};
    graphics_fill_screen(surface, graphics_make_color(0, 0, 0, 255));
    graphics_set_color(graphics_make_color(255, 255, 85, 255), graphics_make_color(0, 0, 0, 255));
    graphics_draw_text(surface, 40, 104, "This ROM needs the Expansion Pak.");
    // The Analogue 3D's is a setting of each game it lists, a flash cartridge's ROMs among them.
    graphics_draw_text(surface, 40, 120, "On an Analogue 3D, turn on this");
    graphics_draw_text(surface, 40, 130, "game's Virtual Expansion Pak.");
    display_show(surface);
    debugf("This ROM needs the Expansion Pak: %u MB of memory. On an Analogue 3D, turn on this game's Virtual Expansion Pak.\n",
           static_cast<unsigned int>(get_memory_size() >> 20));
    for(;;) wait_ms(1000);
  }
  kernel_init();
  // The game never returns; the main thread only gives way to it.
  kthread_new("game", game_stack_bytes, 1, [](void *) {
    mark_stack();
    try {
      return run();
    } catch(std::exception const &error) {
      assertf(false, "%s", error.what());
    }
    return 1;
  }, nullptr);
  for(;;) kthread_yield();
}
