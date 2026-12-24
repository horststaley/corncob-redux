#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// A play session's record, kept on the device for the developer to read later: one line of text for each thing that
// happens, each starting with the seconds since the session began and a kind, then name=value fields. A finished
// session is sent to the developer's receiver only by a build that names one (see session_sender.h). Plain C++ and POSIX,
// so that it is checked on Linux and macOS as well; what is Apple's is in the app.
namespace corncob::ios::telemetry {

// The newest sessions kept, and the bytes all of them may take; a session stops growing at its share of them.
std::size_t constexpr kept_sessions{20};
std::uintmax_t constexpr kept_bytes{50u * 1024u * 1024u};
std::uintmax_t constexpr session_bytes{kept_bytes / 5};
// A frame slower than this is written on its own line, with the scene it was in.
double constexpr slow_frame{0.050};

struct kept_session {
  std::filesystem::path file;
  std::uintmax_t bytes{0};
};
// The session files in the folder, oldest first. Files that are not sessions are left out.
std::vector<kept_session> sessions(std::filesystem::path const &folder);
// Whether a recorder has the file open, as it has from before the file can be found in its folder. Safe from any thread.
bool being_recorded(std::filesystem::path const &file);
// Removes the oldest session files in the folder, by name, until at most keep remain and they take at most budget bytes;
// the removed, oldest first. Files that are not sessions are left alone.
std::vector<std::filesystem::path> prune(std::filesystem::path const &folder, std::size_t keep, std::uintmax_t budget);

// A value as one token of a line: spaces, equals signs and control characters become underscores, and nothing becomes -.
std::string token(std::string_view value);
// An error's message as a session may keep it: the part before its first colon, which says what failed, with any path
// left in that cut to its last part. What follows a colon, such as the file a save went to, can name folders that say
// who the person is or which install the app is.
std::string brief(std::string_view message);

// Each displayed frame's time, gathered over a second at a time, with how many took each whole millisecond, to the
// nearest, up to the last, which counts those of that many or more.
struct frame_window {
  std::array<unsigned int, 101> milliseconds{};
  unsigned int frames{0};
  double shortest{0};
  double longest{0};
  double total{0};
  double work{0};
  double most_work{0};
  unsigned int dropped{0};
  void add(double interval, double work_time, double refresh) noexcept;
  // The milliseconds frames took, each with the count that took it: 16:58,17:2.
  std::string histogram() const;
};

// One session's file, written by a thread of its own, so that the frame that writes a line only appends it to memory.
class recorder {
private:
  using clock = std::chrono::steady_clock;
  std::filesystem::path file;
  int descriptor{-1};
  clock::time_point began;
  // Lines not yet written. The flag guards them rather than a mutex, so that the crash handler can try for them too.
  std::atomic_flag busy;
  std::string pending;
  std::string outgoing;
  std::uintmax_t size{0};
  bool limited{false};
  std::mutex waking;
  std::condition_variable wake;
  std::condition_variable written;
  unsigned long flushes_asked{0};
  unsigned long flushes_done{0};
  bool stopping{false};
  std::thread writer;
  frame_window window;
  double window_began{0};
  std::string scene_now{"-"};

  void lock() noexcept;
  void unlock() noexcept;
  void write_window();
  void drain();
  void run();

public:
  // Starts a session in the folder, made if missing, after pruning the older sessions to leave room for it. Its file is
  // named after the moment given, in UTC. Throws std::runtime_error if the file can't be made.
  recorder(std::filesystem::path const &folder, std::chrono::system_clock::time_point started);
  ~recorder();
  recorder(recorder const &) = delete;
  recorder &operator=(recorder const &) = delete;

  std::filesystem::path const &path() const noexcept {return file;}
  // Seconds since the session began.
  double seconds() const noexcept;
  // A line of a kind, with its fields as name=value pairs, a space apart. Safe from any thread. Recording never throws
  // into the game: a line that memory can't be found for is left out.
  void write(std::string_view kind, std::string_view fields) noexcept;
  template<typename... values> void line(std::string_view const kind, std::format_string<values...> const format, values &&...arguments) noexcept {
    try {
      write(kind, std::format(format, std::forward<values>(arguments)...));
    } catch(...) {
    }
  }
  // A frame shown: the time since the last, the time the app spent on it, and the display's refresh interval, all in
  // seconds. Written once a second, or sooner as the scene changes, and on its own if slower than slow_frame.
  void frame(double interval, double work, double refresh) noexcept;
  // The scene frames are in, as the last context line named it; the frames of the last are written first.
  void set_scene(std::string_view scene) noexcept;
  std::string const &scene() const noexcept {return scene_now;}
  // Waits, a second at most, for every line so far to reach the file, as before the app is suspended.
  void flush();

  // For the crash handler: the file, the start, and the lines not yet written if no one is writing them.
  friend void write_crash(int signal, void const *address, int code) noexcept;
  friend void write_crash_reason(std::string_view kind, std::string_view reason) noexcept;
};

// Writes a crash into the session being recorded, with the signal and a backtrace, before the app ends as it would
// have; for the signals a crash raises: SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP and SIGABRT. Installed once; it writes
// into whichever session records() names, and into none while none does.
void install_crash_handler();
void records(recorder *session) noexcept;
// A crash line, as a signal's handler or the uncaught-exception handler writes it; a line of its own for a reason given.
void write_crash(int signal, void const *address, int code) noexcept;
void write_crash_reason(std::string_view kind, std::string_view reason) noexcept;

} // namespace corncob::ios::telemetry
