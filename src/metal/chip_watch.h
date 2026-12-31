#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace corncob::metal {

// How long the game may wait for the graphics chip, and whether the chip is behind: a wait ran out, there is work it was
// given that hasn't completed, and none has since. While it is, nothing waits for it again, so that the game never
// stands still twice for one stop. It is behind too while it ends every picture for the screen in an error, as the system
// may have it do to an app it has stopped before. Told the time by its caller, in seconds of a clock that never goes back.
// For one thread, but for the counts.
class chip_watch {
public:
  using counter = std::atomic<unsigned int>;
  // Far above any honest wait: the longest stage with one in 210 logged flights, GitHub's Macs' among them, took 0.6 s,
  // and the app's longest silence there was 2.1 s.
  static double constexpr default_limit{3.0};
  // So many pictures in a row that end in an error are no accident: all that can be on their way at once.
  static unsigned int constexpr lost_limit{3};

private:
  double limit;
  std::shared_ptr<counter> completions{std::make_shared<counter>(0)};
  std::shared_ptr<counter> lost{std::make_shared<counter>(0)};
  unsigned int expected{0};
  bool late{false};
  double late_since{0};
  unsigned int completed_then{0};
  double next_try{0};
  std::vector<std::string> notes;

public:
  // The limit in seconds: more than 0, and finite.
  explicit chip_watch(double limit = default_limit);
  // Copied, never moved, which would leave one without its count: a copy shares it.
  chip_watch(chip_watch const &) = default;
  chip_watch &operator=(chip_watch const &) = default;
  // Expects one more completion, whose handler adds one to the count returned, on any thread, even once the watch has gone.
  std::shared_ptr<counter> const &expect() noexcept {
    ++expected;
    return completions;
  }
  // The pictures for the screen that ended in an error since the last that didn't, for their handlers to keep, on any
  // thread, before they add to the count above.
  std::shared_ptr<counter> const &lost_pictures() const noexcept {return lost;}
  // Whether so many were lost that none can be thought to reach the screen.
  bool losing() const noexcept {return lost->load() >= lost_limit;}
  // The seconds a wait may take now: none while the chip is behind.
  double allowance() const noexcept {return late ? 0.0 : limit;}
  // The wait of this name, a token, ran out at now, after waiting so many seconds.
  void ran_out(std::string_view wait, double waited, double now);
  // Whether the chip is still behind at now. A buffer found free doesn't end that, only a completion since the wait, or
  // none left to come: the last may have come just as the wait ran out, and with nothing new given no other would. While
  // pictures are lost, only one that isn't ends it.
  bool behind(double now);
  // Whether to give the screen a picture though the chip is behind: once a second while pictures are lost, as only another
  // can tell whether they still are.
  bool tries(double now);
  // A line for the session's record for each wait that ran out and each time the chip came back, as fields; each once.
  std::vector<std::string> take_notes();
};

} // namespace corncob::metal
