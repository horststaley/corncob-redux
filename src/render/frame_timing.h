#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>

namespace corncob::render {

// The parts of a frame in the game's window, in the order they come. Each mark ends one: the time since the mark
// before it, or since the frame began, goes to the part it names, so the parts add up to the frame.
enum class frame_part : unsigned int {
  input,                                                                       // Window events, menus' bookkeeping and the controls.
  simulation,                                                                  // The game's updates.
  other,                                                                       // Sound, messages and the rest, up to drawing.
  scene,                                                                       // Preparing the 3D views and recording what they draw.
  geometry,                                                                    // Turning the recording into the GPU's vertices.
  draw,                                                                        // Drawing the views: on the CPU, or the GPU's commands.
  readback,                                                                    // Waiting for the GPU and reading its frame back.
  shadows,                                                                     // Shadows cast on the CPU.
  glow,                                                                        // Glow spread on the CPU.
  cockpit,                                                                     // The gunsight, cockpit panel and the frame's 2D.
  copy,                                                                        // Copying the frame on its way to the window.
  overlay,                                                                     // This readout, while it shows.
  upload,                                                                      // Handing the frame to the window's OpenGL.
  swap,                                                                        // Swapping the window's buffers.
  wait,                                                                        // Waiting for events before the next frame.
  count,
};
inline constexpr std::size_t frame_part_count{static_cast<std::size_t>(frame_part::count)};
// Each part's name in the log, a column's name without "_ms".
inline constexpr std::array<std::string_view, frame_part_count> frame_part_names{
  "input", "simulation", "other", "scene", "geometry", "draw", "readback", "shadows", "glow", "cockpit", "copy", "overlay", "upload", "swap", "wait",
};

// One frame: when it began, in seconds since the first, its size and renderer, and each part's milliseconds.
struct frame_record {
  double start{0};
  double total{0};
  std::array<double, frame_part_count> parts{};
  unsigned int width{0};
  unsigned int height{0};
  bool gpu{false};
};

// Times the frames of the game's window, part by part. Marks come from the main thread alone.
class frame_timer {
public:
  using clock = std::chrono::steady_clock;

private:
  clock::time_point first{};
  clock::time_point began{};
  clock::time_point last{};
  std::array<clock::duration, frame_part_count> parts{};
  bool started{false};
  bool timing{false};

public:
  void begin(clock::time_point now = clock::now()) noexcept;
  void mark(frame_part part, clock::time_point now = clock::now()) noexcept;
  // The frame begun last, ended now; what came after its last mark goes to its last part, wait.
  frame_record end(clock::time_point now = clock::now()) noexcept;
  // Forgets the frame begun last, as for a menu's frame.
  void cancel() noexcept {timing = false;}
  bool running() const noexcept {return timing;}
};

// The timer the marks go to, or none, as in tests, captures and while nothing is timed.
inline frame_timer *active_frame_timer{nullptr};
inline void mark_frame(frame_part const part) noexcept {
  if(active_frame_timer && active_frame_timer->running()) active_frame_timer->mark(part);
}

// Frames past a warm-up, summed up: the mean, the 1% and 0.1% lows (the mean of the slowest 1% and 0.1% of frames, at
// least one frame each), the slowest, the frames over 33 ms, and each part's mean, all in milliseconds.
struct frame_summary {
  static double constexpr stutter{1000.0 / 30.0};
  std::size_t frames{0};
  double mean{0};
  double low_1{0};
  double low_01{0};
  double worst{0};
  std::size_t over_33{0};
  std::array<double, frame_part_count> parts{};
};
frame_summary summarise(std::span<frame_record const> records, double warm_up_seconds);

// The log: comment lines starting with '#', a header line, then one comma-separated line a frame, and the summary.
inline constexpr std::string_view frame_log_version{"corncob-frame-times 1"};
void write_log_header(std::ostream &out, std::string_view description);
void write_log_record(std::ostream &out, std::size_t index, frame_record const &record);
// The summary's lines, each starting "# ", as the log ends and the game reports at exit.
std::string summary_text(frame_summary const &summary, double warm_up_seconds);

} // namespace corncob::render
