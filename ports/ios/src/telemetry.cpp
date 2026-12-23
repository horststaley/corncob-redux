#include "telemetry.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <iterator>
#include <set>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace corncob::ios::telemetry {

namespace {

// A session's name: session-YYYYMMDD-HHMMSS.log, or with -2, -3 and on for others begun in the same second.
std::size_t constexpr stamped{std::string_view{"session-YYYYMMDD-HHMMSS"}.size()};

// A session's place in time: its second, then the number its name adds for others begun in that second.
std::pair<std::string, unsigned long> age(std::filesystem::path const &file) {
  auto const name{file.stem().string()};
  unsigned long attempt{1};
  if(name.size() > stamped + 1 && name[stamped] == '-') attempt = std::strtoul(name.c_str() + stamped + 1, nullptr, 10);
  return {name.substr(0, stamped), attempt};
}

// Only a name of that shape is a session's: a file named only something like it is someone else's, and stays.
bool session_name(std::string_view name) {
  auto const digits{[&](std::size_t const count) {
    if(name.size() < count || !std::ranges::all_of(name.substr(0, count), [](char const c){return c >= '0' && c <= '9';})) return false;
    name.remove_prefix(count);
    return true;
  }};
  auto const literal{[&](std::string_view const text) {
    if(!name.starts_with(text)) return false;
    name.remove_prefix(text.size());
    return true;
  }};
  if(!literal("session-") || !digits(8) || !literal("-") || !digits(6)) return false;
  if(literal("-")) {
    std::size_t count{0};
    while(count < name.size() && name[count] >= '0' && name[count] <= '9') ++count;
    if(count == 0 || count > 3 || name.front() == '0' || !digits(count)) return false;
  }
  return name == ".log";
}

bool session_file(std::filesystem::directory_entry const &entry) {
  std::error_code error;
  return session_name(entry.path().filename().string()) && entry.is_regular_file(error);
}

// Writes it all, as far as the file takes it; safe in a signal's handler.
void write_all(int const descriptor, char const *data, std::size_t size) noexcept {
  while(size > 0) {
    auto const done{::write(descriptor, data, size)};
    if(done < 0 && errno == EINTR) continue;
    if(done <= 0) return;
    data += done;
    size -= static_cast<std::size_t>(done);
  }
}

// Text built in a fixed buffer, for the crash handler, which must not allocate. What doesn't fit is left out, but the
// line's end always fits.
struct crash_text {
  std::array<char, 1024> text{};
  std::size_t used{0};
  void add(std::string_view const part) noexcept {
    for(char const c : part) {
      if(used + 1 < text.size()) text[used++] = c;
    }
  }
  void end_line() noexcept {
    text[used++] = '\n';
  }
  void add_token(char const *const part) noexcept {
    if(!part || !*part) {
      add("-");
      return;
    }
    for(char const *at{part}; *at; ++at) {
      char const c{*at};
      add(std::string_view{c == ' ' || c == '=' || static_cast<unsigned char>(c) < 0x20 ? "_" : std::string_view{at, 1}});
    }
  }
  void add_number(unsigned long long value, unsigned int const base = 10, unsigned int const least_digits = 1) noexcept {
    std::array<char, 32> digits{};
    unsigned int count{0};
    do {
      digits[count++] = "0123456789abcdef"[value % base];
      value /= base;
    } while((value != 0 || count < least_digits) && count < digits.size());
    while(count > 0) add(std::string_view{&digits[--count], 1});
  }
  // Seconds, to the millisecond, as the lines' times are written.
  void add_seconds(double const seconds) noexcept {
    auto const milliseconds{static_cast<unsigned long long>(std::max(0.0, seconds) * 1000.0)};
    add_number(milliseconds / 1000);
    add(".");
    add_number(milliseconds % 1000, 10, 3);
  }
  void add_address(void const *const address) noexcept {
    add("0x");
    add_number(reinterpret_cast<std::uintptr_t>(address), 16);
  }
};

char const *signal_name(int const signal) noexcept {
  switch(signal) {
  case SIGSEGV: return "SIGSEGV";
  case SIGBUS: return "SIGBUS";
  case SIGILL: return "SIGILL";
  case SIGFPE: return "SIGFPE";
  case SIGTRAP: return "SIGTRAP";
  case SIGABRT: return "SIGABRT";
  default: return "signal";
  }
}

// The files recorders have open.
std::mutex open_guard;
std::set<std::filesystem::path> open_files;

std::array<int, 6> constexpr crash_signals{SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGABRT};

std::atomic<recorder *> recording{nullptr};
// The crash handlers writing to the recording session: one going away waits for them before it closes its file.
std::atomic<int> crash_writers{0};
static_assert(std::atomic<int>::is_always_lock_free && std::atomic<recorder *>::is_always_lock_free);

// Counts a crash handler in for as long as it writes.
struct crash_writing {
  crash_writing() noexcept {crash_writers.fetch_add(1);}
  ~crash_writing() {crash_writers.fetch_sub(1);}
  crash_writing(crash_writing const &) = delete;
  crash_writing &operator=(crash_writing const &) = delete;
};

void on_crash(int const signal, siginfo_t *const info, void *) {
  // backtrace() and dladdr() aren't promised safe in a handler, and could wait for a lock the crash left held: if
  // writing the crash takes over 3 seconds, the alarm ends the app rather than leave it hanging.
  alarm(3);
  write_crash(signal, info ? info->si_addr : nullptr, info ? info->si_code : 0);
  // The handler was reset as it was called: raised again, the signal ends the app as it would have, with the system's
  // own crash report, once this handler returns.
  raise(signal);
}

} // anonymous namespace

std::vector<kept_session> sessions(std::filesystem::path const &folder) {
  std::vector<kept_session> found;
  std::error_code error;
  for(std::filesystem::directory_iterator entry{folder, error}; !error && entry != std::filesystem::directory_iterator{}; entry.increment(error)) {
    std::error_code size_error;
    if(!session_file(*entry)) continue;
    auto const bytes{entry->file_size(size_error)};
    found.push_back({entry->path(), size_error ? 0 : bytes});
  }
  // Named for the moment each began, so in order of age.
  std::ranges::sort(found, {}, [](kept_session const &session){return age(session.file);});
  return found;
}

bool being_recorded(std::filesystem::path const &file) {
  std::lock_guard const guard{open_guard};
  return open_files.contains(file);
}

std::vector<std::filesystem::path> prune(std::filesystem::path const &folder, std::size_t const keep, std::uintmax_t const budget) {
  auto const kept{sessions(folder)};
  std::uintmax_t total{0};
  for(auto const &session : kept) total += session.bytes;
  std::vector<std::filesystem::path> removed;
  for(auto const &session : kept) {
    if(kept.size() - removed.size() <= keep && total <= budget) break;
    // One that can't be removed still takes its space.
    std::error_code remove_error;
    if(!std::filesystem::remove(session.file, remove_error)) continue;
    removed.push_back(session.file);
    total -= session.bytes;
  }
  return removed;
}

std::string brief(std::string_view message) {
  message = message.substr(0, message.find(':'));
  std::string result;
  while(!message.empty()) {
    auto const space{message.find(' ')};
    auto word{message.substr(0, space)};
    if(auto const slash{word.rfind('/')}; slash != std::string_view::npos) word.remove_prefix(slash + 1);
    result += word;
    if(space == std::string_view::npos) break;
    result += ' ';
    message.remove_prefix(space + 1);
  }
  return token(result);
}

std::string token(std::string_view const value) {
  if(value.empty()) return "-";
  std::string result{value};
  for(char &c : result) {
    if(c == ' ' || c == '=' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f) c = '_';
  }
  return result;
}

void frame_window::add(double const interval, double const work_time, double const refresh) noexcept {
  shortest = frames == 0 ? interval : std::min(shortest, interval);
  longest = frames == 0 ? interval : std::max(longest, interval);
  ++frames;
  ++milliseconds[static_cast<std::size_t>(std::clamp(std::lround(interval * 1000), 0L, static_cast<long>(milliseconds.size() - 1)))];
  total += interval;
  work += work_time;
  most_work = std::max(most_work, work_time);
  // The refreshes a frame took beyond its own were frames the display had nothing new for.
  if(refresh > 0) dropped += static_cast<unsigned int>(std::max(0L, std::lround(interval / refresh) - 1));
}

std::string frame_window::histogram() const {
  std::string text;
  for(std::size_t at{0}; at < milliseconds.size(); ++at) {
    if(milliseconds[at] != 0) std::format_to(std::back_inserter(text), "{}{}:{}", text.empty() ? "" : ",", at, milliseconds[at]);
  }
  return text.empty() ? "-" : text;
}

recorder::recorder(std::filesystem::path const &folder, std::chrono::system_clock::time_point const started) :
  began{clock::now()} {
  std::error_code error;
  std::filesystem::create_directories(folder, error);
  // Room for this session: the others keep what is left of the budget once it has its share.
  auto const removed{prune(folder, kept_sessions - 1, kept_bytes - session_bytes)};
  auto const since_epoch{std::chrono::system_clock::to_time_t(started)};
  std::tm utc{};
  gmtime_r(&since_epoch, &utc);
  std::array<char, 32> stamp{};
  std::strftime(stamp.data(), stamp.size(), "%Y%m%d-%H%M%S", &utc);
  for(unsigned int attempt{1}; descriptor < 0 && attempt < 100; ++attempt) {
    file = folder / std::format("session-{}{}.log", stamp.data(), attempt == 1 ? std::string{} : std::format("-{}", attempt));
    // Marked open under the guard that its making holds, so that no one finds it unmarked.
    std::lock_guard const guard{open_guard};
    auto const marked{open_files.insert(file).second};
    descriptor = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0644);
    if(descriptor >= 0) break;
    auto const refused{errno};
    if(marked) open_files.erase(file);
    if(refused != EEXIST) break;
  }
  if(descriptor < 0) throw std::runtime_error{"cannot make a telemetry session in " + folder.string()};
  // The destructor doesn't run for a constructor that throws, so the file is closed here if what follows does.
  try {
    // The session's time starts as its first line is written, not as the older ones were cleared.
    began = clock::now();
    pending.reserve(64 * 1024);
    outgoing.reserve(64 * 1024);
    std::strftime(stamp.data(), stamp.size(), "%Y-%m-%dT%H:%M:%SZ", &utc);
    line("session", "format=1 began={}", stamp.data());
    if(!removed.empty()) line("pruned", "sessions={} oldest={}", removed.size(), token(removed.front().filename().string()));
    writer = std::thread{[this]{run();}};
  } catch(...) {
    ::close(descriptor);
    std::lock_guard const guard{open_guard};
    open_files.erase(file);
    throw;
  }
}

recorder::~recorder() {
  // The crash handlers let go of the session before it goes: none starts on it now, and any that had are waited for.
  // One that has will end the app as it finishes, within the 3 seconds its alarm allows.
  auto *expected{this};
  recording.compare_exchange_strong(expected, nullptr);
  while(crash_writers.load() > 0) std::this_thread::yield();
  if(window.frames > 0) {
    try {
      write_window();
    } catch(...) {
    }
  }
  write("end", "");
  {
    std::lock_guard const guard{waking};
    stopping = true;
  }
  wake.notify_one();
  writer.join();
  ::close(descriptor);
  std::lock_guard const guard{open_guard};
  open_files.erase(file);
}

void recorder::lock() noexcept {
  while(busy.test_and_set(std::memory_order_acquire)) std::this_thread::yield();
}

void recorder::unlock() noexcept {
  busy.clear(std::memory_order_release);
}

double recorder::seconds() const noexcept {
  return std::chrono::duration<double>(clock::now() - began).count();
}

void recorder::write(std::string_view const kind, std::string_view const fields) noexcept try {
  double const at{seconds()};
  auto const text{std::format("{:.3f} {}{}{}\n", at, kind, fields.empty() ? "" : " ", fields)};
  // The flag is let go however the line goes, even if memory runs out adding it.
  struct holding {
    recorder &owner;
    explicit holding(recorder &owner) : owner{owner} {owner.lock();}
    ~holding() {owner.unlock();}
    holding(holding const &) = delete;
    holding &operator=(holding const &) = delete;
  } const held{*this};
  if(limited) return;
  pending += text;
  size += text.size();
  // A session that reaches its share of the space says so, and then writes no more but a crash.
  if(size >= session_bytes) {
    limited = true;
    std::format_to(std::back_inserter(pending), "{:.3f} limit bytes={}\n", at, size);
  }
} catch(...) {
}

void recorder::frame(double const interval, double const work, double const refresh) noexcept try {
  double const now{seconds()};
  if(window.frames == 0 && window_began <= 0) window_began = now;
  window.add(interval, work, refresh);
  if(interval > slow_frame) line("slow", "ms={:.1f} work={:.1f} scene={}", interval * 1000, work * 1000, scene_now);
  if(now - window_began >= 1.0) {
    write_window();
    window_began = now;
  }
} catch(...) {
  // The second whose line couldn't be made is let go, and the next begins now.
  window = {};
  window_began = seconds();
}

void recorder::write_window() {
  line("frames", "n={} min={:.1f} mean={:.1f} max={:.1f} dropped={} work={:.1f} work_max={:.1f} ms={} scene={}", window.frames, window.shortest * 1000,
       window.total * 1000 / window.frames, window.longest * 1000, window.dropped, window.work * 1000 / window.frames, window.most_work * 1000,
       window.histogram(), scene_now);
  window = {};
}

void recorder::set_scene(std::string_view const scene) noexcept try {
  auto now{token(scene)};
  if(now == scene_now) return;
  // The frames so far were the last scene's: a second's line is never shared between two.
  if(window.frames > 0) {
    write_window();
    window_began = seconds();
  }
  scene_now = std::move(now);
} catch(...) {
}

void recorder::drain() {
  lock();
  std::swap(pending, outgoing);
  unlock();
  if(!outgoing.empty()) write_all(descriptor, outgoing.data(), outgoing.size());
  outgoing.clear();
}

void recorder::run() {
  std::unique_lock guard{waking};
  for(;;) {
    wake.wait_for(guard, std::chrono::milliseconds{250}, [&]{return stopping || flushes_asked != flushes_done;});
    bool const last{stopping};
    auto const asked{flushes_asked};
    guard.unlock();
    drain();
    guard.lock();
    flushes_done = asked;
    written.notify_all();
    if(last) return;
  }
}

void recorder::flush() {
  std::unique_lock guard{waking};
  auto const asked{++flushes_asked};
  wake.notify_one();
  written.wait_for(guard, std::chrono::seconds{1}, [&]{return flushes_done >= asked;});
}

void install_crash_handler() {
  // Its own stack, so that a crash for want of stack still gets written.
  static std::array<char, 64 * 1024> crash_stack;
  stack_t alternate{};
  alternate.ss_sp = crash_stack.data();
  alternate.ss_size = crash_stack.size();
  sigaltstack(&alternate, nullptr);
  struct sigaction action{};
  action.sa_sigaction = on_crash;
  action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
  sigemptyset(&action.sa_mask);
  for(int const signal : crash_signals) sigaction(signal, &action, nullptr);
  // backtrace() loads what it needs the first time; done now, not in the handler.
  std::array<void *, 4> warm{};
  backtrace(warm.data(), static_cast<int>(warm.size()));
}

void records(recorder *const session) noexcept {
  recording.store(session);
}

void write_crash(int const signal, void const *const address, int const code) noexcept {
  crash_writing const writing;
  auto *const session{recording.load()};
  if(!session) return;
  int const descriptor{session->descriptor};
  // The lines waiting, unless the crash came while they were being added to: then they may be half made.
  if(!session->busy.test_and_set(std::memory_order_acquire)) {
    write_all(descriptor, session->pending.data(), session->pending.size());
    session->pending.clear();
  }
  crash_text stamp;
  stamp.add_seconds(session->seconds());
  std::string_view const at{stamp.text.data(), stamp.used};
  crash_text text;
  text.add(at);
  text.add(" crash signal=");
  text.add(signal_name(signal));
  text.add(" number=");
  text.add_number(static_cast<unsigned long long>(signal));
  text.add(" code=");
  // Negative codes are the kernel's own (SI_USER, SI_QUEUE and so on), and say something other than the positive ones.
  if(code < 0) text.add("-");
  text.add_number(code < 0 ? 0ULL - static_cast<unsigned long long>(code) : static_cast<unsigned long long>(code));
  text.add(" address=");
  text.add_address(address);
  text.end_line();
  write_all(descriptor, text.text.data(), text.used);
  // Each frame of the stack: the image it is in, where that image was loaded, and the symbol it is nearest, if it has
  // one, for atos to name against the build's dSYM where it hasn't.
  std::array<void *, 64> frames{};
  int const count{backtrace(frames.data(), static_cast<int>(frames.size()))};
  for(int index{0}; index < count; ++index) {
    text.used = 0;
    text.add(at);
    text.add(" bt n=");
    text.add_number(static_cast<unsigned long long>(index));
    text.add(" addr=");
    text.add_address(frames[static_cast<std::size_t>(index)]);
    Dl_info found{};
    if(dladdr(frames[static_cast<std::size_t>(index)], &found) != 0) {
      text.add(" image=");
      char const *image{found.dli_fname};
      for(char const *at_slash{image}; image && *at_slash; ++at_slash) {
        if(*at_slash == '/') image = at_slash + 1;
      }
      text.add_token(image);
      text.add(" base=");
      text.add_address(found.dli_fbase);
      text.add(" symbol=");
      text.add_token(found.dli_sname);
      if(found.dli_saddr) {
        text.add(" offset=0x");
        text.add_number(static_cast<unsigned long long>(static_cast<char const *>(frames[static_cast<std::size_t>(index)]) - static_cast<char const *>(found.dli_saddr)), 16);
      }
    }
    text.end_line();
    write_all(descriptor, text.text.data(), text.used);
  }
}

void write_crash_reason(std::string_view const kind, std::string_view const reason) noexcept {
  crash_writing const writing;
  auto *const session{recording.load()};
  if(!session) return;
  crash_text text;
  text.add_seconds(session->seconds());
  text.add(" crash ");
  text.add(kind);
  text.add("=");
  std::array<char, 512> reason_text{};
  auto const copied{std::min(reason.size(), reason_text.size() - 1)};
  std::ranges::copy(reason.substr(0, copied), reason_text.begin());
  text.add_token(reason_text.data());
  text.end_line();
  // After the lines waiting, unless another thread is adding to them.
  if(!session->busy.test_and_set(std::memory_order_acquire)) {
    write_all(session->descriptor, session->pending.data(), session->pending.size());
    session->pending.clear();
    session->busy.clear(std::memory_order_release);
  }
  write_all(session->descriptor, text.text.data(), text.used);
}

} // namespace corncob::ios::telemetry
