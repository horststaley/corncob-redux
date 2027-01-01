#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "metal/chip_watch.h"

namespace {

using corncob::metal::chip_watch;
using lines = std::vector<std::string>;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

void limit_checks() {
  for(double const wrong : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
    bool refused{false};
    try {
      chip_watch const watch{wrong};
    } catch(std::invalid_argument const &) {
      refused = true;
    }
    require(refused, "a limit that is no time was taken");
  }
  require(chip_watch{}.allowance() == chip_watch::default_limit, "a wait isn't allowed the default limit");
}

void late_checks() {
  /// One stop is told of once, holds up one wait alone, and ends only with a completion since
  chip_watch watch{2.5};
  auto complete{[count = watch.expect()]{++*count;}};
  for(unsigned int more{0}; more != 4; ++more) watch.expect();
  complete();
  require(watch.allowance() == 2.5 && !watch.behind(1) && watch.take_notes().empty(), "a chip never waited for is behind");
  watch.ran_out("buffers", 2.5004, 10);
  require(watch.allowance() == 0 && watch.behind(10) && watch.behind(11), "a wait that ran out doesn't leave the chip behind");
  watch.ran_out("screen", 0, 12);
  require(watch.take_notes() == lines{"state=late wait=buffers waited=2.500"}, "a stop isn't told of once, by its first wait");
  require(watch.take_notes().empty(), "a note is handed over twice");
  std::thread{complete}.join();
  require(watch.allowance() == 0, "the chip came back before anyone looked");
  require(!watch.behind(13.25) && watch.allowance() == 2.5, "a completion doesn't bring the chip back");
  require(!watch.behind(14) && watch.take_notes() == lines{"state=back after=3.250"}, "the chip's return isn't told of once");
  // Another stop, over before the next look, at the same moment.
  watch.ran_out("screen", 2.5, 20);
  complete();
  require(!watch.behind(20) && watch.take_notes() == lines{"state=late wait=screen waited=2.500", "state=back after=0.000"}, "a second stop isn't told of in order");
}

void last_completion_checks() {
  /// The last completion there is to come may come after the wait ran out but before the watch hears of that
  chip_watch watch{1};
  auto const count{watch.expect()};
  ++*count;
  watch.ran_out("screen", 1, 5);
  require(!watch.behind(5) && watch.take_notes().size() == 2, "a chip with nothing left to do is behind for good");
  // Others still to come leave it behind until one does.
  watch.expect();
  watch.expect();
  ++*count;
  watch.ran_out("screen", 1, 6);
  require(watch.behind(7), "a chip with work left and none done since isn't behind");
  ++*count;
  require(!watch.behind(8), "the last completion doesn't bring the chip back");
  // A look at an earlier time tells of no time gone, never of less than none.
  watch.take_notes();
  watch.ran_out("screen", 1, 10);
  require(!watch.behind(9) && watch.take_notes().back() == "state=back after=0.000", "the chip came back before it fell behind");
}

void counter_checks() {
  /// The count may wrap, and outlives the watch
  auto watch{std::make_unique<chip_watch>(1)};
  auto const count{watch->expect()};
  require(watch->expect() == count, "completions aren't all counted together");
  *count = std::numeric_limits<unsigned int>::max();
  watch->ran_out("views", 1, 1);
  ++*count;
  require(*count == 0 && !watch->behind(2), "a count that wraps isn't seen");
  // A watch moved from still has it too.
  chip_watch other{std::move(*watch)};
  require(!watch->behind(3) && watch->expect() == count && other.expect() == count, "a watch moved from is without its count");
  watch.reset();
  ++*count;
  require(*count == 1, "the count went with the watch");
}

void lost_checks() {
  /// Three pictures in a row that end in an error leave the chip behind, though it completes them, until one doesn't
  chip_watch watch{1};
  auto const lost{watch.lost_pictures()};
  auto const lose{[&]{
    auto const count{watch.expect()};
    ++*lost;
    ++*count;
  }};
  auto const show{[&]{
    auto const count{watch.expect()};
    *lost = 0;
    ++*count;
  }};
  lose();
  lose();
  require(!watch.losing() && !watch.behind(1) && !watch.tries(1), "two lost pictures leave the chip behind");
  show();
  lose();
  lose();
  require(!watch.behind(2) && watch.take_notes().empty(), "pictures lost apart are counted together");
  lose();
  require(watch.losing() && watch.behind(3) && watch.allowance() == 0, "three lost pictures don't leave the chip behind");
  require(watch.take_notes() == lines{"state=late wait=screen lost=3"}, "lost pictures aren't told of once");
  require(watch.tries(3) && !watch.tries(3.9) && watch.tries(4), "another picture isn't tried once a second");
  lose();
  require(watch.behind(4.5) && watch.take_notes().empty(), "a picture lost brings the chip back");
  show();
  require(!watch.behind(5) && !watch.tries(5) && watch.take_notes() == lines{"state=back after=2.000"}, "one that isn't doesn't");
  // Lost after a wait ran out, their completions don't bring it back either.
  watch.expect();
  watch.ran_out("screen", 1, 6);
  for(unsigned int more{0}; more != 3; ++more) lose();
  require(watch.behind(7) && watch.tries(7) && watch.take_notes() == lines{"state=late wait=screen waited=1.000"}, "pictures lost after a wait ran out bring the chip back");
  show();
  require(!watch.behind(8), "a picture after those doesn't");
  // No other watch's.
  for(unsigned int more{0}; more != 3; ++more) lose();
  watch = chip_watch{1};
  require(!watch.behind(9) && *watch.lost_pictures() == 0, "an old watch's lost pictures count for the new one");
}

void thread_checks() {
  /// Handlers on other threads complete work at any moment: while a wait runs out, while the chip is looked at, and once
  /// another watch is in the place of theirs. None is lost, and none counts for the other watch
  unsigned int constexpr handlers{3};
  unsigned int constexpr each{20000};
  for(unsigned int round{0}; round < 50; ++round) {
    chip_watch watch{1};
    auto const count{watch.expect()};
    for(unsigned int more{1}; more < handlers * each; ++more) watch.expect();
    {
      std::vector<std::jthread> threads;
      for(unsigned int thread{0}; thread < handlers; ++thread) {
        threads.emplace_back([held = count] {
          for(unsigned int done{0}; done < each; ++done) ++*held;
        });
      }
      // More is always to come, or all has, so the chip is back in the end each time.
      for(unsigned int stop{0}; stop < 5; ++stop) {
        watch.ran_out("buffers", 1, 1);
        while(watch.behind(2)) std::this_thread::yield();
      }
      watch = chip_watch{1};
    }
    require(*count == handlers * each, "a completion on another thread was lost");
    require(*watch.expect() == 0, "an old watch's completions count for the new one");
  }
  // The third picture lost, after a wait ran out: its completion never brings the chip back, whenever it is looked at.
  for(unsigned int round{0}; round < 2000; ++round) {
    chip_watch watch{1};
    auto const count{watch.expect()};
    auto const lost{watch.lost_pictures()};
    watch.expect();
    *lost = 2;
    watch.ran_out("screen", 1, 1);
    std::jthread const handler{[count, lost] {
      ++*lost;
      ++*count;
    }};
    while(!watch.losing()) require(watch.behind(2), "a picture lost on another thread brings the chip back");
    require(watch.behind(2), "three pictures lost on another thread don't leave the chip behind");
  }
}

} // anonymous namespace

int main() {
  try {
    limit_checks();
    late_checks();
    last_completion_checks();
    counter_checks();
    lost_checks();
    thread_checks();
  } catch(std::exception const &error) {
    std::cerr << error.what() << '\n';
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
