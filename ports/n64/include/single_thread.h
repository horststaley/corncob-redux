#pragma once

// The N64 runs the game on one thread, and its C++ library has no threads: these stand in for the locks the game
// names, for code that never starts a thread there. Waiting for something that is not yet so would wait forever, so it stops.
#ifndef _GLIBCXX_HAS_GTHREADS

#include <cstdlib>
#include <mutex>

namespace std {

class mutex {
public:
  constexpr mutex() noexcept = default;
  mutex(mutex const &) = delete;
  mutex &operator=(mutex const &) = delete;
  void lock() noexcept {}
  bool try_lock() noexcept {return true;}
  void unlock() noexcept {}
};

class condition_variable {
public:
  void notify_one() noexcept {}
  void notify_all() noexcept {}
  template<typename Predicate> void wait(unique_lock<mutex> &, Predicate ready) {
    if(!ready()) abort();
  }
};

} // namespace std

#endif // _GLIBCXX_HAS_GTHREADS
