// Corncob Redux on the Nintendo 64: free flight in White Sands, drawn on the N64's graphics chips.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <malloc.h>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <libdragon.h>
#include "game/flight_scene.h"
#include "game/joystick.h"
#include "game/session.h"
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
uint16_t volatile buttons_pressed{0};

void read_controller(void *) {
  joypad_poll();
  buttons_pressed = buttons_pressed | joypad_get_buttons_pressed(JOYPAD_PORT_1).raw;
}

struct controller {
  joypad_inputs_t pad;                                                         // As it is now.
  joypad_buttons_t pressed;                                                    // Since the last take.
};

controller take_controller() noexcept {
  disable_interrupts();
  controller const taken{joypad_get_inputs(JOYPAD_PORT_1), {.raw = buttons_pressed}};
  buttons_pressed = 0;
  enable_interrupts();
  return taken;
}

// The frame the CPU draws when the RDP can't, 16 bits a pixel, for the RDP to copy to the display's, centred. The RDP
// reads it after the CPU has moved on, so the CPU waits for it to be done with the last one first.
surface_t cpu_frame;

void present(render::framebuffer const &frame) {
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
  rdpq_set_scissor(0, 0, screen_width, screen_height);
  rdpq_set_mode_copy(false);
  rdpq_tex_blit(&cpu_frame, static_cast<float>((screen_width - width) / 2), static_cast<float>((screen_height - height) / 2), nullptr);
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

// One flight: its session, its renderer and, while the benchmark flies it, its scripted pilot.
struct flight {
  std::unique_ptr<game::session> game;
  std::unique_ptr<graphics::scene_renderer> renderer;
  std::unique_ptr<game::scripted_flight> scripted;
};

graphics::scene_settings view_settings() {
  graphics::scene_settings settings;
  settings.resolution = {screen_width, screen_height};
  settings.render_threads = 1;
  // The RDP draws the 3D views, through the renderer's backend, as the PC's GPU renderer does.
  settings.renderer = graphics::renderer_kind::gpu;
  // The original's ground dots, an eighth of what the PC draws by default.
  settings.ground_points = graphics::scene_settings::original_ground_points;
  return settings;
}

flight start_flight(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, graphics::world_backend &backend,
                    game::flight_scene const *const scene = nullptr) {
  // The flight this one replaces may have frames still queued for the RSP, which reads model corners its scene keeps:
  // they are read before that scene goes.
  rspq_wait();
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
  made.renderer = std::make_unique<graphics::scene_renderer>(geometry, cockpit, render::video_mode::ega_low);
  made.renderer->configure(view_settings());
  made.renderer->attach(&backend);
  made.renderer->finish_on_gpu(true);
  made.renderer->initialise(made.game->camera().position, made.game->random_stream());
  return made;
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
  enum class stage {runway, airfield, done};
  stage current{stage::done};
  double stage_start{0};
  std::array<stage_result, 2> results{{{.name{"Runway start"}, .key{"runway"}}, {.name{"Over the airfield"}, .key{"airfield"}}}};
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
    auto &result{results[current == stage::runway ? 0 : 1]};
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
      current = current == stage::runway ? stage::airfield : stage::done;
      stage_start = second_start = now;
      second_frames = 0;
    }
    return over;
  }
};

// A stage's results as the results screen shows them, 39 characters a line at most, to fit the screen's 320 pixels.
std::array<std::string, 5> summary_lines(stage_result const &result) {
  auto const summary{render::summarise(result.frames, 0)};
  auto const part{[&](render::frame_part const which){return fixed(summary.parts[static_cast<std::size_t>(which)], 0);}};
  using enum render::frame_part;
  return {
    std::string{result.name} + ": " + fixed(summary.mean > 0 ? 1000 / summary.mean : 0) + " fps",
    "  slowest second " + fixed(result.slowest_second) + " fps",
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
  std::array<char const *, 4> constexpr menu{"Resume", "Fly again", "Frame rate", "Benchmark"};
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
    profile::sampling = bench.flying_scene();
#endif // CORNCOB_N64_PROFILE
    auto const [pad, pressed]{take_controller()};
    auto &game{*current.game};
    bool const benchmarking{bench.running()};
    // A press that works the menu or the results, or starts a flight afresh, doesn't reach the flight it leads to.
    bool held{paused || showing_results};
    if(showing_results) {
      // The benchmark's results stay up until Start.
      if(pressed.start) {
        showing_results = false;
        current = start_flight(geometry, cockpit, backend);
      }
    } else if(paused) {
      if(pressed.d_up) menu_choice = (menu_choice + static_cast<unsigned int>(menu.size()) - 1) % static_cast<unsigned int>(menu.size());
      if(pressed.d_down) menu_choice = (menu_choice + 1) % static_cast<unsigned int>(menu.size());
      if(pressed.start || pressed.b) paused = false;
      if(pressed.a) {
        paused = false;
        if(menu_choice == 1) current = start_flight(geometry, cockpit, backend);
        if(menu_choice == 2) show_rate = !show_rate;
        if(menu_choice == 3) {
          current = start_flight(geometry, cockpit, backend);
          bench.begin(seconds_now());
        }
      }
      if(!paused) current.game->suspend_clock();
    } else if(!benchmarking && pressed.start) {
      if(game.finished()) {
        current = start_flight(geometry, cockpit, backend);
        held = true;
      } else {
        paused = true;
        menu_choice = 0;
      }
    }
    auto &flying{*current.game};
    game::input_state input;
    if(!held && !paused && !benchmarking) {
      bool const walking{flying.player() == game::player_mode::on_foot && !flying.remote_control()};
      input = controller_input(pad, walking);
      if(pressed.c_up) flying.press(game::action::toggle_flaps);
      if(pressed.c_down) flying.press(flying.render_camera().external ? game::action::first_person : game::action::third_person);
    }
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
      } else {
        flying.update_frame(flight_now, input);
      }
    }
    render::mark_frame(render::frame_part::simulation);
    auto const observer{flying.render_camera()};
    graphics::instrument_telemetry const telemetry{
      .aircraft{flying.craft()},
      .controls{input.stick},
      .paused{flying.is_paused() || paused},
      .completed{flying.statistics().objectives_completed != 0},
      .autopilot{flying.autopilot_engaged()},
      .low_altitude{flying.low_altitude_warning()},
      .timer{static_cast<uint16_t>(flying.timer())},
      .bombs{flying.bomb_supply()},
      .rocket_colour{flying.rocket_indicator_colour()},
      .damage{&flying.aircraft_damage()},
    };
    auto const *const panel{flying.player() == game::player_mode::in_aircraft ? &telemetry : nullptr};
    surface_t *const surface{display_get()};
    render::mark_frame(render::frame_part::swap);
    rdpq_attach(surface, &depth);
    text.begin_frame();
    if(showing_results) {
      overlay::box(0, 0, screen_width, screen_height, RGBA32(0, 0, 0, 255));
      text.text(8, 8, "Corncob Redux N64 benchmark");
      text.text(8, 20, memory_line());
      int y{40};
      for(auto const &result : bench.outcome()) {
        for(auto const &line : summary_lines(result)) {
          text.text(8, y, line);
          y += 12;
        }
        y += 8;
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
      auto &renderer{*current.renderer};
      backend.settle();
      auto const timer_value{static_cast<uint16_t>(flying.timer())};
      bool kept{false};
      if(backend.finishes_frames()) {
        kept = renderer.render_kept(flying.world(), observer, flying.frame_number(), timer_value, flying.random_stream(), frame, panel);
        last_polygons = kept ? backend.polygons() : 0;
      } else {
        last_polygons = renderer.render(flying.world(), observer, flying.frame_number(), timer_value, flying.random_stream(), frame, panel).polygons;
      }
      if(!kept) {
        if(!backend.failure().empty() && !reported_failure) {
          debugf("The RDP stopped drawing: %s\n", backend.failure().c_str());
          reported_failure = true;
        }
        present(frame);
      }
    }
    render::mark_frame(render::frame_part::copy);
    if(!showing_results && !paused) {
      if(show_rate || benchmarking) {
        text.text(4, 4, fixed(shown_rate) + " fps " + fixed(shown_milliseconds, 0) + " ms" + (benchmarking ? "  benchmark" : ""));
      }
      // The PC's notices name its keys after a dash, which the N64 leaves off.
      if(auto const message{flying.message().substr(0, flying.message().find(" - "))}; !message.empty()) {
        text.text(4, 16, message, graphics_make_color(255, 255, 255, 255));
      }
      if(flying.finished() && !benchmarking) text.text(92, 60, "Start: fly again");
    }
    // Paused, the frame shown keeps the text it was drawn with, which isn't drawn over it again; only the menu is.
    if(paused) {
      overlay::box(96, 40, 128, 16 + 12 * static_cast<int>(menu.size()), RGBA32(0, 0, 0, 255));
      for(unsigned int item{0}; item != menu.size(); ++item) {
        std::string line{item == menu_choice ? "> " : "  "};
        line += menu[item];
        if(item == 2) line += show_rate ? ": on" : ": off";
        text.text(104, 48 + 12 * static_cast<int>(item), line, item == menu_choice ? graphics_make_color(255, 255, 85, 255) : graphics_make_color(255, 255, 255, 255));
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
      debugf("%s frame %u: %u polygons\n", bench.flying_scene() ? "Airfield" : "Runway", shown_frame, last_polygons);
      std::array<unsigned int, 8> constexpr airfield_stills{40, 80, 120, 160, 200, 240, 280, 300};
      if((!bench.flying_scene() && shown_frame == 15) || (bench.flying_scene() && std::ranges::contains(airfield_stills, shown_frame))) {
        rspq_wait();
        debugf("Still: %s frame %u\n", bench.flying_scene() ? "airfield" : "runway", shown_frame);
        dump(*surface);
      }
#endif // CORNCOB_N64_STILLS
      bool const scene_finished{current.scripted && current.scripted->finished()};
      if(bench.record(record, last_polygons, shown, scene_finished)) {
        if(bench.flying_scene()) {
          current = start_flight(geometry, cockpit, backend, landing);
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
  vi_install_vblank_handler(read_controller, nullptr);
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
