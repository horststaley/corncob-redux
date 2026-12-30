#include "game_thread.h"
#include <chrono>
#include <condition_variable>
#include <format>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace corncob::android {

namespace {

using clock = std::chrono::steady_clock;

} // anonymous namespace

struct game_thread::shared {
  double const limit;
  std::function<void(double)> const frame;
  std::mutex guard;                                                            // Held only to look at and change what follows.
  std::condition_variable changed;
  std::vector<std::function<void()>> given;                                    // Not yet begun.
  std::optional<double> asked;                                                 // The refresh that a frame is asked for.
  std::optional<clock::time_point> began;                                      // What is now being done.
  std::optional<double> overran;                                               // How long what was late took, until told.
  bool ending{false};

  shared(double const limit, std::function<void(double)> frame) : limit{limit}, frame{std::move(frame)} {}

  bool idle() const {return given.empty() && !asked && !began;}
  double seconds() const {return began ? std::chrono::duration<double>(clock::now() - *began).count() : 0;}

  void run() {
    std::unique_lock lock{guard};
    for(;;) {
      changed.wait(lock, [&]{return ending || !given.empty() || asked;});
      if(ending && given.empty()) return;
      auto work{std::exchange(given, {})};
      auto const at{work.empty() ? std::exchange(asked, std::nullopt) : std::nullopt};
      began = clock::now();
      lock.unlock();
      for(auto &each : work) {
        each();
        // Goes with all it owns before it counts as done, and while nobody is kept waiting for the guard.
        each = {};
      }
      if(at) frame(*at);
      lock.lock();
      if(double const took{seconds()}; took > limit) overran = took;
      began.reset();
      changed.notify_all();
    }
  }
};

game_thread::game_thread(double const limit, std::function<void(double at)> frame) : state{std::make_shared<shared>(limit, std::move(frame))} {
  // Never joined, as that could wait for ever: it ends by itself, and its state with it.
  std::thread{[state = state]{state->run();}}.detach();
}

game_thread::~game_thread() {
  std::lock_guard const lock{state->guard};
  state->ending = true;
  state->changed.notify_all();
}

void game_thread::give(std::function<void()> work) {
  std::lock_guard const lock{state->guard};
  state->given.push_back(std::move(work));
  state->changed.notify_all();
}

void game_thread::refresh(double const at) {
  std::lock_guard const lock{state->guard};
  state->asked = at;
  state->changed.notify_all();
}

void game_thread::skip() {
  std::lock_guard const lock{state->guard};
  state->asked.reset();
  state->changed.notify_all();
}

bool game_thread::wait(double const limit) const {
  std::unique_lock lock{state->guard};
  return state->changed.wait_for(lock, std::chrono::duration<double>{limit}, [&]{return state->idle();});
}

std::optional<std::string> game_thread::note() {
  std::lock_guard const lock{state->guard};
  if(auto const took{std::exchange(state->overran, std::nullopt)}) {
    told = false;
    return std::format("what=game took={:.2f}", *took);
  }
  if(told || !(state->seconds() > state->limit)) return std::nullopt;
  told = true;
  return std::format("what=game late={:.2f}", state->limit);
}

} // namespace corncob::android
