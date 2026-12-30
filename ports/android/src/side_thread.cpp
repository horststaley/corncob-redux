#include "side_thread.h"
#include <chrono>
#include <condition_variable>
#include <deque>
#include <format>
#include <mutex>
#include <thread>
#include <utility>

namespace corncob::android {

namespace {

using clock = std::chrono::steady_clock;

struct piece {
  std::function<void()> work;
  clock::time_point given;
  double limit;

  double seconds() const {return std::chrono::duration<double>(clock::now() - given).count();}
};

} // anonymous namespace

struct side_thread::shared {
  std::mutex guard;                                                            // Held only to look at and change what follows.
  std::condition_variable changed;
  std::deque<piece> pieces;                                                    // Not yet done, the first of them being worked on.
  std::optional<double> overran;                                               // How long late work took, until told.
  bool ending{false};

  void run() {
    std::unique_lock lock{guard};
    for(;;) {
      changed.wait(lock, [&]{return ending || !pieces.empty();});
      if(pieces.empty()) return;
      auto work{std::exchange(pieces.front().work, {})};
      lock.unlock();
      work();
      // Goes with all it owns before it counts as done.
      work = {};
      lock.lock();
      if(double const took{pieces.front().seconds()}; took > pieces.front().limit) overran = took;
      pieces.pop_front();
      changed.notify_all();
    }
  }
};

side_thread::side_thread(std::string_view const name) :
  state{std::make_shared<shared>()},
  name{name} {
  // Never joined, as that could wait for ever: it ends by itself, and its state with it.
  std::thread{[state = state]{state->run();}}.detach();
}

side_thread::~side_thread() {
  std::lock_guard const lock{state->guard};
  state->ending = true;
  state->changed.notify_all();
}

void side_thread::give(double const limit, std::function<void()> work) {
  std::lock_guard const lock{state->guard};
  state->pieces.push_back({std::move(work), clock::now(), limit});
  state->changed.notify_all();
}

bool side_thread::done() const {
  std::lock_guard const lock{state->guard};
  return state->pieces.empty();
}

bool side_thread::wait(double const limit) const {
  std::unique_lock lock{state->guard};
  return state->changed.wait_for(lock, std::chrono::duration<double>{limit}, [&]{return state->pieces.empty();});
}

bool side_thread::late() const {
  std::lock_guard const lock{state->guard};
  return !state->pieces.empty() && state->pieces.front().seconds() > state->pieces.front().limit;
}

std::optional<std::string> side_thread::note() {
  std::lock_guard const lock{state->guard};
  if(auto const took{std::exchange(state->overran, std::nullopt)}) {
    told = false;
    return std::format("what={} took={:.2f}", name, *took);
  }
  if(told || state->pieces.empty() || !(state->pieces.front().seconds() > state->pieces.front().limit)) return std::nullopt;
  told = true;
  return std::format("what={} late={:.2f}", name, state->pieces.front().limit);
}

} // namespace corncob::android
