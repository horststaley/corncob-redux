#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace corncob::android {

// The game's own thread, so that Android's main one, which brings the touches and whose app Android ends if it doesn't
// answer for 5 seconds, needn't wait for the game, or for what the game waits for. All that happens is given to it as work,
// which is done in the order given, and before another frame begins; and a frame is asked for at each refresh. It may still
// run once the game_thread is gone, and so its work must own all that it uses; and it must not throw. All here is for the
// one thread that made it.
class game_thread {
private:
  struct shared;
  std::shared_ptr<shared> state;
  bool told{false};                                                            // That what it now does is late.

public:
  // Draws a frame for the refresh at that time. Late is what is done in one go, all the work waiting or a frame, and not done
  // after so many seconds.
  game_thread(double limit, std::function<void(double at)> frame);
  // What was given is still done.
  ~game_thread();
  game_thread(game_thread const &) = delete;
  game_thread &operator=(game_thread const &) = delete;

  void give(std::function<void()> work);
  // Asks for a frame. While one is still being drawn the next waits for it, but only one does, for the latest refresh.
  void refresh(double at);
  // Takes back a frame asked for that hasn't begun.
  void skip();
  // Waits until nothing is left to do, but no longer than so many seconds: whether nothing is.
  bool wait(double limit) const;
  // For the session's record, once each: that the game is late, and how long it took in the end.
  std::optional<std::string> note();
};

} // namespace corncob::android
