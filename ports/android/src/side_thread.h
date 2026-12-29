#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace corncob::android {

// A thread of its own for work that may wait on the system without a limit, the screen's or the sound's, so that the
// game's thread never does: it waits for the work only as long as it says, and goes on without.
// Work is done one after another, in the order given. It may still run once the side_thread is gone, when it is never waited
// for, and so must own all that it uses; and it must not throw. All else here is for the one thread that made it.
class side_thread {
private:
  struct shared;
  std::shared_ptr<shared> state;
  std::string name;
  bool told{false};                                                            // That the work now going on is late.

public:
  explicit side_thread(std::string_view name);
  // What was given is still done.
  ~side_thread();
  side_thread(side_thread const &) = delete;
  side_thread &operator=(side_thread const &) = delete;

  // Gives it work, which is late once it isn't done after so many seconds.
  void give(double limit, std::function<void()> work);
  // Whether all that was given is done: what it used can then be used here, until more is given.
  bool done() const;
  // Waits for that, but no longer than so many seconds: whether it is.
  bool wait(double limit) const;
  bool late() const;
  // For the session's record, once each: that work is late, and how long late work took in the end.
  std::optional<std::string> note();
};

} // namespace corncob::android
