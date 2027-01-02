#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/session.h"
#include "graphics/chase_hud.h"
#include "ports/ios/src/flight_controls.h"
#include "resources/assets.h"
#include "resources/geometry_bank.h"
#include "resources/radio_messages.h"
#include "world/theatre_catalog.h"
#include "world/world.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace ios = corncob::ios;
using slider = ios::throttle_slider;

unsigned int failures{0};

void check(bool const passed, std::string_view const what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

double constexpr travel{180.0};                                                // A point for each of the throttle's settings.

// A slider and an engine that does as it asks, unless it refuses, a frame at a time.
struct flown {
  slider throttle;
  unsigned int engine{100};
  unsigned int most{200};
  bool refuses{false};
  double now{0};
  unsigned int asked{0};                                                       // How many times the slider asked for a setting.
  std::optional<ios::throttle_drag> ended;

  flown() {
    throttle.measure(travel);
  }
  void frame() {
    now += 1.0 / 60.0;
    auto const result{throttle.frame(engine, most, now)};
    if(result.setting) {
      ++asked;
      if(!refuses) engine = *result.setting;
    }
    if(result.ended) ended = result.ended;
  }
  void down(double const y, double const x = 40.0) {
    check(throttle.touch(x, y, now), "a finger isn't taken");
    frame();
  }
  void to(double const y, double const x = 40.0) {
    throttle.move(x, y, now);
    frame();
  }
};

void check_touch() {
  /// Wherever a finger goes down, and however long it rests there, the throttle stays
  for(double const y : {0.0, 50.0, 180.0, 230.0, 400.0}) {
    flown hand;
    hand.down(y);
    for(double const trembling : {1.0, -2.0, 5.0, -6.0, 6.0}) hand.to(y + trembling);
    check(hand.engine == 100 && hand.asked == 0 && !hand.throttle.braking(), "a touch alone moves the throttle or brakes");
    hand.throttle.lift(40, y, hand.now);
    hand.frame();
    check(hand.engine == 100 && hand.ended && hand.ended->from == 100 && hand.ended->to == 100, "a touch that lifts moves the throttle");
  }
}

void check_mapping() {
  /// The throttle moves as far as the finger does, from wherever it went down, and stays where it is left
  for(double const y : {10.0, 90.0, 300.0}) {
    flown hand;
    hand.down(y);
    hand.to(y - slider::slop - 1);
    check(hand.engine == 101, "the first point past the slop moves the throttle by more or less than itself");
    hand.to(y - slider::slop - 50);
    check(hand.engine == 150, "50 points up aren't 50 settings");
    hand.to(y - slider::slop + 20);
    check(hand.engine == 80, "and back down past the start");
    hand.throttle.lift(40, y - slider::slop + 10, hand.now);
    hand.frame();
    check(hand.engine == 90 && !hand.throttle.touched(), "the last movement, made as the finger lifts, is lost");
    check(hand.ended && hand.ended->from == 100 && hand.ended->to == 90 && hand.ended->braked == 0, "the drag is told of wrongly");
    for(int frame{0}; frame < 60; ++frame) hand.frame();
    check(hand.engine == 90, "the throttle doesn't stay where it was left");
  }
  // From idle to full, over the whole travel, however small the steps.
  flown hand;
  hand.engine = 20;
  hand.down(200);
  for(double y{200 - slider::slop}; y > 200 - slider::slop - travel; y -= 0.3) hand.to(y);
  hand.to(200 - slider::slop - travel);
  check(hand.engine == 200, "the whole travel isn't idle to full");
  // What goes past full is dropped, so that turning back acts at once.
  hand.to(-300);
  hand.to(-290);
  check(hand.engine == 190, "a finger past full has to come all the way back");
}

void check_brakes() {
  flown hand;
  hand.engine = 60;
  hand.down(100);
  hand.to(100 + slider::slop + 40);
  check(hand.engine == 20 && !hand.throttle.braking(), "closing the throttle to idle brakes");
  hand.to(100 + slider::slop + 40 + slider::brakes_on - 1);
  check(!hand.throttle.braking(), "the brakes go on too soon");
  hand.to(100 + slider::slop + 40 + slider::brakes_on);
  check(hand.throttle.braking() && hand.engine == 20, "pulling below idle doesn't brake");
  hand.to(100 + slider::slop + 40 + slider::brakes_off + 1);
  check(hand.throttle.braking(), "a thumb that eases a little lets the brakes go");
  for(int frame{0}; frame < 60; ++frame) hand.frame();
  check(hand.throttle.braking(), "the brakes don't stay on while held");
  hand.to(100 + slider::slop + 40 + slider::brakes_off - 1);
  check(!hand.throttle.braking() && hand.engine == 20, "a thumb that has eased nearly to idle still brakes");
  // To the throttle and back leaves nothing on.
  hand.to(100 + slider::slop + 40 - 30);
  check(!hand.throttle.braking() && hand.engine == 50, "sliding back up to the throttle leaves the brakes on");
  hand.to(400);
  check(hand.throttle.braking() && hand.engine == 20 && hand.throttle.pulled() == slider::deepest, "sliding down again doesn't brake");
  hand.to(400 - slider::deepest - 10);
  check(!hand.throttle.braking() && hand.engine == 30, "a finger past the deepest pull has to come all the way back");
  hand.to(400);
  hand.throttle.lift(40, 400, hand.now);
  check(!hand.throttle.braking() && hand.throttle.pulled() == 0, "letting go leaves the brakes on until the next frame");
  hand.frame();
  check(!hand.throttle.braking() && hand.engine == 20, "letting go leaves the brakes on, or the throttle off idle");
  check(hand.ended && hand.ended->braked > 1.0 && hand.ended->braked < hand.ended->held, "the time braked is told of wrongly");
}

void check_steering() {
  /// One thumb brakes and steers
  flown hand;
  hand.engine = 20;
  hand.down(100, 40);
  hand.to(130, 90);
  check(hand.throttle.braking() && hand.throttle.steering() == 0, "going on to the brakes askew steers");
  hand.to(130, 90 + slider::steer_slack);
  check(hand.throttle.steering() == 0, "a thumb a little to the side steers");
  hand.to(130, 90 + (slider::steer_slack + slider::steer_reach) / 2);
  check(std::abs(hand.throttle.steering() - 0.5) < 1e-9, "half way over isn't half the rudder");
  hand.to(130, 0);
  check(hand.throttle.steering() == -1, "all the way over to the left isn't all of the rudder");
  hand.to(100, 0);
  check(!hand.throttle.braking() && hand.throttle.steering() == 0, "off the brakes the thumb still steers");
  hand.throttle.cancel(hand.now);
  check(hand.throttle.steering() == 0, "a cancelled touch still steers");
}

void check_lost() {
  /// A touch lost or cancelled, at any moment, lets go of everything, and the next begins afresh
  for(double const y : {100.0, 60.0, 200.0, 500.0}) {
    flown hand;
    hand.down(100);
    hand.to(y);
    auto const before{hand.engine};
    hand.throttle.move(40, y - 60, hand.now);
    auto const ended{hand.throttle.cancel(hand.now)};
    check(ended && ended->to == before, "a cancelled touch isn't told of");
    check(!hand.throttle.touched() && !hand.throttle.braking() && hand.throttle.pulled() == 0, "a cancelled touch keeps hold");
    hand.frame();
    check(hand.engine == before, "a cancelled touch still moves the throttle");
    hand.throttle.move(40, 0, hand.now);
    hand.frame();
    check(hand.engine == before && !hand.throttle.cancel(hand.now), "a finger already let go of moves the throttle");
    hand.down(300);
    hand.to(290);
    check(hand.engine == std::min(before + 4, 200u) && !hand.throttle.braking(), "the touch after a cancelled one doesn't begin afresh");
  }
  // Cancelled between lifting and the frame after it.
  flown hand;
  hand.down(100);
  hand.throttle.lift(40, 50, hand.now);
  check(hand.throttle.cancel(hand.now).has_value(), "a touch cancelled as it lifts isn't told of");
  hand.frame();
  check(hand.engine == 100, "a touch cancelled as it lifts moves the throttle");
  // A finger that drags keeps hold, and one that rests, as a palm may, gives way.
  hand.down(100);
  hand.ended.reset();
  hand.down(300);
  check(hand.ended && hand.ended->from == 100 && hand.ended->to == 100, "a palm that gives way isn't told of");
  hand.to(284);
  check(hand.engine == 110, "a palm at rest keeps a thumb from the slider");
  check(!hand.throttle.touch(40, 0, hand.now), "a second finger takes the slider from the first");
  hand.to(274);
  check(hand.engine == 120, "a second finger moves the throttle");
  // One finger lifts and the next goes down and drags before a frame: both count, and each is told of.
  {
    flown quick;
    quick.down(100);
    quick.to(100 - slider::slop - 20);
    quick.throttle.lift(40, 100 - slider::slop - 30, quick.now);
    check(quick.throttle.touch(40, 300, quick.now), "a finger that has lifted keeps the next from the slider");
    quick.throttle.move(40, 300 + slider::slop + 5, quick.now);
    quick.frame();
    check(quick.engine == 125 && quick.asked == 2, "two fingers in a frame don't both count");
    check(quick.ended && quick.ended->from == 100 && quick.ended->to == 130, "the first of two fingers in a frame is told of wrongly");
    quick.to(300 + slider::slop + 15);
    check(quick.engine == 115, "the second of two fingers in a frame doesn't go on");
    quick.throttle.lift(40, 300, quick.now);
    quick.throttle.touch(40, 100, quick.now);
    auto const cancelled{quick.throttle.cancel(quick.now)};
    check(cancelled && cancelled->from == 130, "a tap cancelled after a drag is told of in its place");
    quick.frame();
    check(quick.engine == 115 && !quick.throttle.touched(), "one of two cancelled fingers moves the throttle");
  }
  // One that drags and lifts, and a tap after it, all before a frame: the drag counts.
  {
    flown quick;
    quick.down(100);
    quick.throttle.move(40, 100 - slider::slop - 20, quick.now);
    quick.throttle.lift(40, 100 - slider::slop - 30, quick.now);
    quick.throttle.touch(40, 300, quick.now);
    quick.throttle.lift(40, 300, quick.now);
    quick.frame();
    check(quick.engine == 130 && quick.ended && quick.ended->to == 130, "a tap takes the place of the drag before it");
  }
  // Sideways with the brakes on, and lifted there, all before a frame: the record has how far it steered.
  {
    flown quick;
    quick.engine = 20;
    quick.down(100);
    quick.to(300);
    quick.throttle.lift(40 + slider::steer_reach, 300, quick.now);
    quick.frame();
    check(quick.ended && quick.ended->steered == 1, "a finger that steers as it lifts isn't told of");
  }
  // Out past the slop and back between two frames is a drag, and counts the way back.
  {
    flown quick;
    quick.down(100);
    quick.throttle.move(40, 100 - slider::slop - 10, quick.now);
    check(!quick.throttle.touch(40, 300, quick.now), "a finger that drags gives way before the next frame");
    quick.throttle.move(40, 100 - slider::slop, quick.now);
    quick.frame();
    check(quick.engine == 100, "a finger out and back moves the throttle");
    quick.to(100 - slider::slop + 5);
    check(quick.engine == 95, "a finger out and back before a frame doesn't drag");
  }
  // A place that is none is as if the finger hadn't moved, and the drag goes on after it.
  for(double const odd : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}) {
    hand.to(odd);
    hand.to(274, odd);
    check(hand.engine == 120, "a finger nowhere moves the throttle");
  }
  hand.to(264);
  check(hand.engine == 130, "a drag ends at a finger nowhere");
}

void check_record() {
  /// The lines the session keeps
  auto const plain{ios::describe(ios::throttle_drag{.from{160}, .to{60}, .held{0.5}, .braked{0}, .steered{0}})};
  check(plain == std::vector<std::string>{"control=throttle from=160 to=60 held=0.500"}, "a drag's line is wrong");
  auto const braked{ios::describe(ios::throttle_drag{.from{60}, .to{20}, .held{2}, .braked{1.25}, .steered{-0.5}})};
  check(braked == std::vector<std::string>{"control=throttle from=60 to=20 held=2.000", "control=brakes held=1.250 steer=-0.50"}, "a pull's lines are wrong");
  check(ios::describe(ios::rudder_drag{.left{0.25}, .right{1}, .held{0.75}}) == "control=rudder left=0.25 right=1.00 held=0.750", "the rudder's line is wrong");
}

void check_others() {
  /// What else changes the throttle under a finger wins until the finger moves, which then goes on from there
  flown hand;
  hand.down(100);
  hand.to(74);
  check(hand.engine == 120, "a drag before a key is wrong");
  auto const asked{hand.asked};
  for(unsigned int const key : {140u, 160u, 180u, 60u}) {
    hand.engine = key;
    for(int frame{0}; frame < 5; ++frame) hand.frame();
    check(hand.engine == key && hand.asked == asked, "a resting finger fights a key");
  }
  {
    flown still;
    still.down(100);
    still.engine = 140;
    still.throttle.lift(40, 100, still.now);
    still.frame();
    check(still.engine == 140 && still.ended && still.ended->from == 100 && still.ended->to == 100, "a key's change is told of as the resting finger's");
  }
  hand.to(64);
  check(hand.engine == 70, "a finger that moves after a key doesn't go on from what the key left");
  // So a run-up: the brakes stay on as a key opens the throttle, and a thumb coming back lets them go first.
  {
    flown brakes;
    brakes.engine = 20;
    brakes.down(100);
    brakes.to(200);
    brakes.engine = 60;
    for(int frame{0}; frame < 5; ++frame) brakes.frame();
    check(brakes.engine == 60 && brakes.throttle.braking(), "a key lets go of brakes that are held");
    brakes.most = 50;
    brakes.to(200 - slider::deepest);
    check(brakes.engine == 60 && !brakes.throttle.braking() && brakes.throttle.pulled() == 0, "coming off the brakes moves the throttle, or leaves them on");
    brakes.most = 200;
    brakes.to(200 - slider::deepest - 10);
    check(brakes.engine == 70, "the drag doesn't go on from what a key left while braking");
  }
  // Damage takes the most down.
  hand.most = 90;
  hand.to(14);
  check(hand.engine == 90, "a drag goes over a damaged engine's most");
  hand.engine = hand.most = 85;
  hand.frame();
  check(hand.engine == 85, "a resting finger fights damage");
  hand.to(24);
  check(hand.engine == 75, "a drag after damage doesn't go on from it");
  // An engine that refuses, as in a crash landing, isn't fought, and is taken up from where it is once it takes the slider.
  hand.refuses = true;
  hand.engine = 20;
  hand.to(-50);
  check(hand.engine == 20, "a refusing engine moved");
  hand.refuses = false;
  hand.frame();
  check(hand.engine == 20, "what a refusing engine was asked for is given to it later");
  hand.to(-60);
  check(hand.engine == 30, "a drag after a refusal doesn't begin from idle");
  // An aircraft whose engine is gone has a most of 0.
  hand.engine = 20;
  hand.most = 0;
  hand.to(-200);
  check(hand.engine == 20, "an engine that is gone is opened");
  // A key opens the throttle while the thumb brakes: the brakes stay on until the thumb lets them go.
  hand.most = 200;
  hand.to(100);
  check(hand.throttle.braking(), "the thumb doesn't brake");
  hand.engine = 100;
  hand.frame();
  check(hand.throttle.braking() && hand.engine == 100, "a key lets go of the thumb's brakes");
}

void check_rudder() {
  ios::rudder_slider rudder;
  rudder.measure(86);
  check(rudder.value() == 0 && !rudder.release(0), "a rudder nobody touches is over");
  for(double const at : {0.0, 80.0, 170.0}) {
    check(rudder.touch(at, 1) && rudder.value() == 0, "a touch alone puts the rudder over");
    rudder.move(at + 40);
    check(!rudder.touch(at + 50, 1), "a second finger takes the rudder from the first");
    rudder.move(std::numeric_limits<double>::quiet_NaN());
    check(rudder.value() > 0, "a finger nowhere moves the rudder");
    rudder.move(at + ios::rudder_slider::slack);
    check(rudder.value() == 0, "a trembling thumb puts the rudder over");
    double before{-2};
    for(double x{-120}; x <= 120; x += 0.5) {
      rudder.move(at + x);
      double const value{rudder.value()};
      check(value >= before && value >= -1 && value <= 1, "the rudder doesn't follow the finger");
      rudder.move(at - x);
      check(std::abs(rudder.value() + value) < 1e-12, "the rudder goes further one way than the other");
      before = value;
    }
    rudder.move(at + 46);
    check(std::abs(rudder.value() - 0.5) < 1e-9, "half way over isn't half the rudder");
    auto const ended{rudder.release(3)};
    check(rudder.value() == 0 && !rudder.touched(), "the rudder isn't centred when let go");
    check(ended && ended->held == 2 && ended->left == 1 && ended->right == 1, "the rudder's drag is told of wrongly");
  }
}

void check_odd() {
  /// No length of track, and no place, gives a setting, a pull or a rudder that is none
  double constexpr inf{std::numeric_limits<double>::infinity()};
  double constexpr huge{std::numeric_limits<double>::max()};
  for(double const length : {std::numeric_limits<double>::quiet_NaN(), inf, -inf, -5.0, 0.0, 1e-300, huge}) {
    ios::rudder_slider rudder;
    rudder.measure(length);
    flown hand;
    hand.throttle.measure(length);
    hand.down(0);
    for(double const at : {7.0, -7.0, huge, -huge, 30.0, huge, huge, -huge, -30.0}) {
      hand.to(at, -at);
      check(hand.engine >= 20 && hand.engine <= 200, "an odd track takes the throttle out of range");
      check(hand.throttle.pulled() >= 0 && hand.throttle.pulled() <= slider::deepest, "an odd track pulls the slider off its end");
      check(std::abs(hand.throttle.steering()) <= 1, "an odd place steers too far");
      rudder.touch(-at, 0);
      rudder.move(at);
      check(std::abs(rudder.value()) <= 1, "an odd rudder is over too far");
    }
  }
}

void check_fuzz() {
  /// Fingers anywhere, keys, damage and lost touches, in any order, never take the throttle out of range or leave the brakes on
  std::mt19937 random{262};
  auto below{[&](unsigned int const count){return static_cast<unsigned int>(random() % count);}};
  for(unsigned int run{0}; run < 400; ++run) {
    flown hand;
    hand.throttle.measure(1.0 + below(400));
    hand.engine = 20 + below(181);
    double y{static_cast<double>(below(400))};
    for(unsigned int step{0}; step < 200; ++step) {
      double const odd{below(50) == 0 ? (below(2) == 0 ? std::numeric_limits<double>::quiet_NaN() : std::numeric_limits<double>::infinity()) : 0.0};
      y += static_cast<double>(below(81)) - 40.0;
      double const x{static_cast<double>(below(400))};
      switch(below(12)) {
      case 0:
        hand.throttle.touch(x, y + odd, hand.now);
        break;
      case 1:
        hand.throttle.lift(x, y + odd, hand.now);
        check(!hand.throttle.braking() && hand.throttle.steering() == 0, "the brakes are on with the finger lifted");
        break;
      case 2:
        hand.throttle.cancel(hand.now);
        check(!hand.throttle.braking() && hand.throttle.steering() == 0, "the brakes are on with the touch cancelled");
        break;
      case 3:
        hand.engine = std::min(hand.engine + 20, hand.most);
        break;
      case 4:
        hand.engine = std::max(hand.engine, 40u) - 20;
        break;
      case 5:
        if(hand.most > 40) hand.most = hand.most * 95 / 100;
        hand.engine = std::min(hand.engine, hand.most);
        break;
      default:
        hand.throttle.move(x, y + odd, hand.now);
        break;
      }
      auto const before{hand.engine};
      auto const asked{hand.asked};
      hand.frame();
      check(hand.engine >= 20 && hand.engine <= hand.most, "the throttle is out of range");
      check(hand.asked == asked || hand.engine != before, "the slider asks for what the engine has");
      check(!hand.throttle.braking() || hand.throttle.touched(), "the brakes are on with no finger");
      check(std::abs(hand.throttle.steering()) <= 1 && (hand.throttle.braking() || hand.throttle.steering() == 0), "a finger steers off the brakes, or too far");
      check(hand.throttle.pulled() >= 0 && hand.throttle.pulled() <= slider::deepest, "the knob is off its track");
    }
  }
}

// A screen, and the part of it clear of its notch and corners, in points, with how many pixels each point is.
struct screen {
  std::string name;
  double across;
  double down;
  double left;
  double top;
  double width;
  double height;
  double scale;
};
std::array<screen, 14> const screens{{{"iPhone", 874, 402, 62, 0, 750, 381, 3}, {"largest iPhone", 956, 440, 62, 0, 832, 419, 3}, {"iPhone Duo", 594, 432, 0, 0, 594, 432, 3},
                                      {"iPhone Duo, landscape", 678, 466, 84, 0, 594, 432, 3}, {"unfolded iPhone Duo", 951, 669, 0, 0, 951, 635, 3}, {"iPad", 1210, 834, 0, 24, 1210, 790, 2},
                                      {"small iPad", 1133, 744, 0, 24, 1133, 700, 2}, {"large iPad", 1376, 1032, 0, 24, 1376, 988, 2}, {"small iPhone", 844, 390, 47, 0, 750, 369, 3},
                                      {"smallest iPhone", 667, 375, 0, 0, 667, 375, 2},
                                      // Those the emulator's tests have: a phone with its camera at its side or without, a small phone, and a tablet.
                                      {"Android phone", 914, 411, 50, 0, 864, 411, 2.625}, {"Android phone without a cutout", 914, 411, 0, 0, 914, 411, 2.625},
                                      {"small Android phone", 640, 360, 0, 0, 640, 360, 2}, {"Android tablet", 1280, 800, 0, 24, 1280, 776, 2}}};

// Every size of iPhone that runs iOS 17 or later, those of Display Zoom among them, turned on its side: how many points
// across and down, and pixels to a point. What a phone keeps clear for its notch isn't published for each, least of all
// with Display Zoom, so each has a range of it. iPads, whose sizes are many, are a range from the smallest to the largest
// at More Space, 1590x1192, and from the longest to the squarest.
std::vector<screen> every_screen() {
  std::vector<screen> all{screens.begin(), screens.end()};
  auto add{[&](double const across, double const down, double const scale, double const side, double const top, double const foot){
    all.push_back({std::format("{:.0f}x{:.0f} at {:.3f}, {:.0f} clear at the sides and {:.0f} at the foot", across, down, scale, side, foot),
                   across, down, side, top, across - 2 * side, down - top - foot, scale});
  }};
  add(568, 320, 750 / 320.0, 0, 0, 0);
  for(auto const &[across, down, pixels] : {std::array{693, 320, 1080}, {693, 320, 1125}, {693, 320, 1170}, {693, 320, 1179}, {693, 320, 1206}, {812, 375, 828}, {812, 375, 1080},
                                            {812, 375, 1125}, {812, 375, 1242}, {812, 375, 1260}, {812, 375, 1284}, {812, 375, 1290}, {812, 375, 1320}, {844, 390, 1170},
                                            {852, 393, 1179}, {874, 402, 1206}, {896, 414, 828}, {896, 414, 1242}, {912, 420, 1260}, {926, 428, 1284}, {932, 430, 1290}, {956, 440, 1320}}) {
    // The iPhone Air keeps most clear, 68 at the sides, and those that zoom to 693x320 at most 62.
    for(double side{36}; side <= (down == 320 ? 64 : 72); side += 4) {
      for(double const foot : {16, 21}) add(across, down, static_cast<double>(pixels) / down, side, 0, foot);
    }
  }
  for(double across{1024}; across <= 1600; across += 16) {
    for(double const shape : {0.65, 0.67, 0.69, 0.71, 0.73, 0.75, 0.76}) {
      for(double const foot : {0, 20}) add(across, std::round(across * shape), 2, 0, 24, foot);
    }
  }
  return all;
}

// Where the cockpit's gauges are, as the app places the frame, at most 1920 across, and the panel in it by whole steps.
ios::menu_place gauges_on(screen const &each) {
  double const shrink{std::min(1.0, 1920.0 / (each.width * each.scale))};
  double const width{std::floor(each.width * each.scale * shrink)};
  double const height{std::floor(each.height * each.scale * shrink)};
  double const fits{std::min(width / 640.0, height / 350.0)};
  double const panel{fits >= 1.0 ? std::floor(fits) : fits};
  double const point{std::min(each.width / width, each.height / height)};
  return {each.left + (width - 640 * panel) / 2 * point, each.top + (height - 150 * panel) * point, 640 * panel * point, 150 * panel * point};
}

double gap_between(ios::menu_place const &one, ios::menu_place const &other, bool const round) {
  if(round) return std::hypot(one.left + one.width / 2 - other.left - other.width / 2, one.top + one.height / 2 - other.top - other.height / 2) - (one.width + other.width) / 2;
  return std::max({other.left - one.left - one.width, one.left - other.left - other.width, other.top - one.top - one.height, one.top - other.top - other.height});
}

// FAST by the weapons, or on foot by the pilot's actions: what a thumb that holds it or reaches for one of them needs. The large
// button first, and the smaller ones.
void check_fast(screen const &each, std::string const &on, ios::menu_place const &fast, std::span<std::pair<std::string_view, ios::menu_place> const> const round, bool const told) {
  bool const roomy{each.width >= 600 && each.height >= 600};
  auto const &[corner_name, corner]{round.front()};
  double nearest{std::numeric_limits<double>::infinity()};
  std::string gaps;
  for(auto const &[name, place] : round) {
    double const gap{gap_between(fast, place, true)};
    nearest = std::min(nearest, gap);
    gaps += std::format("{}{:.0f} from {}", gaps.empty() ? "" : ", ", gap, name);
    // Each has 8 points of slack, so that neither's is the other's.
    check(gap >= 15.99, std::format("FAST is {:.1f} points from {}{}", gap, name, on));
  }
  // But on an iPad whose gauges raise it alone, over the cannon.
  check(nearest < (roomy && !told ? 32 : 16.01), std::format("FAST is {:.1f} points from the nearest button{}", nearest, on));
  // Large: more than any other but the one in the corner, and than any button of the row along the top is high.
  check(fast.width == fast.height && fast.width > round[1].second.width && fast.width < corner.width, std::format("FAST is {:.0f} points{}", fast.width, on));
  check(fast.width >= (roomy ? 96 : each.down > 360 ? 60 : each.down > 320 ? 58 : 50), std::format("FAST is only {:.0f} points{}", fast.width, on));
  // Within a thumb's reach: from where it rests, on the large button, and from the edge that the hand holds.
  double const from_corner{gap_between(fast, corner, true) + (fast.width + corner.width) / 2};
  double const from_edge{each.left + each.width - fast.left - fast.width / 2};
  check(from_corner <= (roomy ? 220 : 165) && from_edge <= (roomy ? 260 : 205), std::format("FAST is {:.0f} points from {} and {:.0f} from the edge{}", from_corner, corner_name, from_edge, on));
  // Right of the middle, so that the other hand has the throttle, the rudder or the stick to itself.
  check(fast.left > each.left + each.width / 2, "FAST is the left thumb's too" + on);
  if(told) std::cout << std::format("{}: FAST is {:.0f} points across, {}; its middle {:.0f} from {}'s and {:.0f} from the edge\n", on.substr(1), fast.width, gaps, from_corner, corner_name, from_edge);
}

// What is below a place in flight: the gauges, or else the screen's foot.
double floor_below(screen const &each, ios::menu_place const &place, bool const panel) {
  auto const gauges{gauges_on(each)};
  bool const over{panel && place.left < gauges.left + gauges.width && gauges.left < place.left + place.width};
  return over ? gauges.top : each.top + each.height;
}

void check_layouts() {
  /// On every screen, with the gauges and without, each control is on it, big enough for a thumb, and clear of the gauges
  /// and of the others
  std::array<std::string_view, 6> constexpr row{"LEVEL", "FLAPS", "AUTO", "MORE", "VIEW", "MENU"};
  auto const all{every_screen()};
  for(auto const &each : all) {
    // Only an iPhone with Display Zoom is so low, and then the pop-out's buttons, and an iPhone SE's throttle, are smaller.
    bool const low{each.down <= 320};
    double const least_cell{low ? 32.0 : each.down <= 360 ? 41.0 : 44.0};
    ios::menu_place const area{each.left, each.top, each.width, each.height};
    for(bool const panel : {true, false}) {
      std::string const on{std::format(" on the {}{}", each.name, panel ? "" : " without the gauges")};
      auto const gauges{gauges_on(each)};
      auto const places{ios::lay_out_flight(area, panel ? std::optional{gauges} : std::nullopt)};
      std::vector<std::pair<std::string_view, ios::menu_place>> shown{{"the guns", places.guns}, {"the missile", places.missile}, {"the cannon", places.cannon}, {"the bomb", places.bomb}, {"FAST", places.fast},
                                                                      {"the throttle", places.throttle}, {"the rudder", places.rudder}};
      for(std::size_t index{0}; index < row.size(); ++index) shown.emplace_back(row[index], places.row[index]);
      for(std::size_t index{0}; index < shown.size(); ++index) {
        auto const &[name, place]{shown[index]};
        check(place.left >= area.left && place.top >= area.top && place.left + place.width <= area.left + area.width && place.top + place.height <= area.top + area.height,
              std::format("{} is off the screen{}", name, on));
        check(place.width >= 44 && place.height >= 44, std::format("{} is too small for a thumb{}", name, on));
        if(panel) check(gap_between(place, gauges, false) >= 0, std::format("{} is over the gauges{}", name, on));
        for(std::size_t other{index + 1}; other < shown.size(); ++other) {
          double const gap{gap_between(place, shown[other].second, index < 5 && other < 5)};
          check(gap >= 7.99, std::format("{} and {} are {:.1f} points apart{}", name, shown[other].first, gap, on));
        }
      }
      for(std::size_t index{0}; index < row.size(); ++index) {
        check(gap_between(places.between, places.row[index], false) >= 0, std::format("the pop-out's place is over {}{}", row[index], on));
      }
      check(places.between.left >= area.left && places.between.top >= area.top && places.between.left + places.between.width <= area.left + area.width
              && places.between.top + places.between.height <= area.top + area.height && places.between.width >= 0 && places.between.height >= 0,
            "the pop-out's place is off the screen" + on);
      check(places.travel >= (low ? 90 : 110), std::format("the throttle has {:.0f} points to move in{}", places.travel, on));
      double const top{places.idle - places.travel - places.knob / 2};
      double const foot{places.idle + slider::deepest + places.knob / 2};
      check(top >= places.throttle.top && foot <= places.throttle.top + places.throttle.height, "the throttle's knob leaves its track" + on);
      check(places.rudder.width >= 120, std::format("the rudder is {:.0f} points across{}", places.rudder.width, on));
      check_fast(each, on, places.fast, std::span{shown}.first(4), &each - all.data() < std::ssize(screens));
      // The weapons are as low as the gauges below them let them be: FAST raises none.
      double least{std::numeric_limits<double>::infinity()};
      for(auto const &[name, place] : std::span{shown}.first(3)) least = std::min(least, floor_below(each, place, panel) - place.top - place.height);
      check(std::abs(least - 8) < 1e-9, std::format("the weapons are {:.1f} points above what is below them{}", least, on));
      for(std::size_t index{0}; index < 7; ++index) {
        check(gap_between(places.between, shown[index].second, false) >= 4, std::format("the pop-out's place is over {}{}", shown[index].first, on));
      }
      if(panel) check(gap_between(places.between, gauges, false) >= 0, "the pop-out's place is over the gauges" + on);
      // MORE's fourteen.
      auto const more{ios::lay_out_grid(places.between, 14, places.cell, 8, places.middle)};
      auto const whole{more.whole()};
      check(more.cell >= least_cell && more.across * more.down >= 14, std::format("the pop-out's buttons are {:.0f} points{}", more.cell, on));
      check(whole.left >= places.between.left && whole.top >= places.between.top && whole.left + whole.width <= places.between.left + places.between.width + 1e-9
              && whole.top + whole.height <= places.between.top + places.between.height + 1e-9, "the pop-out leaves its place" + on);
      if(&each - all.data() >= std::ssize(screens)) continue;
      std::cout << std::format("{}{}: the throttle moves {:.0f} points, the rudder is {:.0f} across, the row's buttons {:.0f}, the guns {:.0f} and the rest {:.0f}\n", each.name,
                               panel ? "" : " without the gauges", places.travel, places.rudder.width, places.row[0].width, places.guns.width, places.missile.width);
    }
  }
  // An area that is none is laid out all the same, somehow.
  for(double const odd : {-1.0, 1e300, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
    ios::lay_out_flight({odd, odd, odd, odd}, ios::menu_place{odd, odd, odd, odd});
    ios::lay_out_flight({0, 0, odd, odd}, ios::menu_place{odd, 0, 50, odd});
    auto const grid{ios::lay_out_grid({0, 0, odd, 100}, 14, 50, 8)};
    check(grid.across >= 1 && grid.across <= 14 && grid.across * grid.down >= 14, std::format("a place {} wide has a grid of {} by {}", odd, grid.across, grid.down));
  }
  check(ios::button_grid{.left{5}, .top{0}, .cell{50}, .gap{8}, .across{0}, .down{0}}.place(3).left == 5, "a grid of no columns places its buttons across");
  for(double const size : {0.0, 1.0, 50.0}) {
    auto const places{ios::lay_out_flight({0, 0, size, size}, ios::menu_place{0, 0, size, size})};
    check(places.travel >= 1 && places.rudder.width >= 0 && places.throttle.height >= 0 && places.between.width >= 0 && places.between.height >= 0, "a view of no size has places of less than none");
  }
}

void check_walk_layouts() {
  /// On foot too each control is on every screen, big enough for a thumb and clear of the others, and MORE's nine open among them
  std::array<std::string_view, 4> constexpr row{"LEVEL", "MORE", "VIEW", "MENU"};
  auto const all{every_screen()};
  for(auto const &each : all) {
    bool const low{each.down <= 320};
    double const least_cell{!low ? 44.0 : each.across < 600 ? 32.0 : 36.0};
    std::string const on{std::format(" on foot on the {}", each.name)};
    ios::menu_place const area{each.left, each.top, each.width, each.height};
    auto on_screen{[&](ios::menu_place const &place){
      return place.left >= area.left && place.top >= area.top && place.left + place.width <= area.left + area.width && place.top + place.height <= area.top + area.height;
    }};
    auto const places{ios::lay_out_walk(area)};
    std::vector<std::pair<std::string_view, ios::menu_place>> shown{{"FIRE", places.fire}, {"JUMP", places.jump}, {"DROP", places.drop}, {"PLANT", places.plant}, {"BOOM", places.boom}, {"FAST", places.fast},
                                                                    {"the stick", places.stick}};
    std::size_t const round{shown.size()};
    for(std::size_t index{0}; index < row.size(); ++index) shown.emplace_back(row[index], places.row[index]);
    for(std::size_t index{0}; index < shown.size(); ++index) {
      auto const &[name, place]{shown[index]};
      check(on_screen(place), std::format("{} is off the screen{}", name, on));
      check(place.width >= 44 && place.height >= 44, std::format("{} is too small for a thumb{}", name, on));
      for(std::size_t other{index + 1}; other < shown.size(); ++other) {
        double const gap{gap_between(place, shown[other].second, index < round && other < round)};
        check(gap >= 7.99, std::format("{} and {} are {:.1f} points apart{}", name, shown[other].first, gap, on));
      }
      check(name == "PLANT" || name == "BOOM" || name == "DROP" || gap_between(places.between, place, false) >= 4, std::format("the pop-out's place is over {}{}", name, on));
      check(gap_between(places.between, place, false) >= 0, std::format("the pop-out's place touches {}{}", name, on));
      check(gap_between(places.hint, place, false) >= 0, std::format("the hint is over {}{}", name, on));
    }
    check_fast(each, on, places.fast, std::span{shown}.first(5), &each - all.data() < std::ssize(screens));
    // As large in flight, but for a little where the weapons are smaller too; and by FIRE as it is by the guns, wherever those two
    // are as large and the gauges raise all of the weapons or none, and not FAST alone.
    auto const flying{ios::lay_out_flight(area, gauges_on(each))};
    check(std::abs(flying.fast.width - places.fast.width) <= 8, std::format("FAST is {:.0f} points in flight and {:.0f}{}", flying.fast.width, places.fast.width, on));
    ios::menu_place const usual{places.fast.left + flying.guns.left - places.fire.left, 0, places.fast.width, places.fast.height};
    bool const alone{floor_below(each, usual, true) < floor_below(each, flying.missile, true)};
    if(flying.guns.width == places.fire.width && !alone) {
      check(std::abs((flying.fast.left - flying.guns.left) - (places.fast.left - places.fire.left)) < 1e-9 && std::abs((flying.fast.top - flying.guns.top) - (places.fast.top - places.fire.top)) < 1e-9,
            "FAST is elsewhere by FIRE than by the guns" + on);
    }
    check(gap_between(places.fast, places.stick_reach, false) >= 8, "FAST is within the stick's reach" + on);
    check(on_screen(places.hint) && on_screen(places.between), "the hint or the pop-out's place is off the screen" + on);
    auto const more{ios::lay_out_grid(places.between, 9, places.cell, 8, places.middle)};
    auto const whole{more.whole()};
    check(more.cell >= least_cell && more.across * more.down >= 9, std::format("the pop-out's buttons are {:.0f} points{}", more.cell, on));
    check(whole.left >= places.between.left && whole.top >= places.between.top && whole.left + whole.width <= places.between.left + places.between.width + 1e-9
            && whole.top + whole.height <= places.between.top + places.between.height + 1e-9, "the pop-out leaves its place" + on);
  }
}

// Where a mission's guide is on a screen, in points, edges and all, with the longest words that come with an arrow or without.
ios::menu_place guide_on(screen const &each, std::string const &words, bool const arrow, bool const buttons = true) {
  ios::menu_place const area{each.left, each.top, each.width, each.height};
  graphics::walking_guide guide{.words{words}, .towards{}, .from_top{buttons ? ios::guide_from_top(area, area) : 0.0}};
  if(arrow) guide.towards = {.bearing{0.5}, .steps{1'234}};
  auto const drawn{graphics::lay_out_guide(guide, {0, 0, static_cast<int>(each.width * each.scale), static_cast<int>(each.height * each.scale)})};
  double const reach{drawn.half_width + drawn.edge};
  double left{1e9};
  double right{0};
  double top{1e9};
  double foot{0};
  for(auto const &stroke : drawn.strokes) {
    for(auto const &end : {stroke.from, stroke.to}) {
      left = std::min(left, end.x - reach);
      right = std::max(right, end.x + reach);
      top = std::min(top, end.y - reach);
      foot = std::max(foot, end.y + reach);
    }
  }
  // and its plate
  double const plate{drawn.plate_half_width + 1.5};
  left = std::min(left, drawn.plate->from.x - plate);
  right = std::max(right, drawn.plate->to.x + plate);
  top = std::min(top, drawn.plate->from.y - plate);
  foot = std::max(foot, drawn.plate->from.y + plate);
  return {each.left + left / each.scale, each.top + top / each.scale, (right - left) / each.scale, (foot - top) / each.scale};
}

void check_guide() {
  /// What a mission on foot says over the picture is on every screen, clear of its notch and corners, of every control, whether or
  /// not it shows then, and of the hint; above the middle, where the pistol points; and where a radio box covers all of it
  auto const box{corncob::resources::read_radio_message(corncob::resources::radio_notice::saucer_burst).border};
  for(auto const &each : every_screen()) {
    ios::menu_place const area{each.left, each.top, each.width, each.height};
    auto const places{ios::lay_out_walk(area)};
    std::vector<std::pair<std::string_view, ios::menu_place>> shown{{"FIRE", places.fire}, {"JUMP", places.jump}, {"DROP", places.drop}, {"PLANT", places.plant}, {"BOOM", places.boom},
                                                                    {"FAST", places.fast}, {"the stick", places.stick}, {"the hint", places.hint}};
    for(auto const &place : places.row) shown.emplace_back("the row", place);
    ios::menu_place const radio{area.left + box.left / 640.0 * area.width, area.top + box.top / 350.0 * area.height, box.width / 640.0 * area.width, box.height / 350.0 * area.height};
    auto within{[](ios::menu_place const &place, ios::menu_place const &whole){
      return place.left >= whole.left && place.top >= whole.top && place.left + place.width <= whole.left + whole.width && place.top + place.height <= whole.top + whole.height;
    }};
    for(auto const &[words, arrow] : {std::pair{"TAKE THEM TO THE TREE", true}, {"TOO FAR OFF: SET IT OFF", false}}) {
      std::string const on{std::format(" on the {}", each.name)};
      auto const guide{guide_on(each, words, arrow)};
      check(within(guide, area), "the guide leaves the clear part of the screen" + on);
      for(auto const &[name, place] : shown) {
        double const gap{gap_between(guide, place, false)};
        check(gap >= 2, std::format("{} is {:.1f} points from the guide{}", name, gap, on));
      }
      check(guide.top + guide.height < area.top + area.height * 0.45, std::format("the guide reaches {:.2f} of the way down{}", (guide.top + guide.height - area.top) / area.height, on));
      // what the app itself says, such as that a controller is connected, is in the middle, a line of 24 points with 14 over and under it
      check(guide.top + guide.height <= each.down / 2 - 30, "the app's own message covers a part of the guide" + on);
      check(within(guide, radio), "a radio box covers a part of the guide" + on);
    }
  }
  // Without touch buttons, as on a computer, it is at the top, wholly above every box that a mission on foot shows.
  auto without{every_screen()};
  for(auto const &[across, down] : {std::pair{320.0, 200.0}, {640.0, 350.0}, {1024.0, 768.0}, {1920.0, 1080.0}, {3440.0, 1440.0}}) without.push_back({"computer", across, down, 0, 0, across, down, 1});
  for(auto const &each : without) {
    for(auto const &[words, arrow] : {std::pair{"TAKE THEM TO THE TREE", true}, {"TOO FAR OFF: SET IT OFF", false}}) {
      auto const guide{guide_on(each, words, arrow, false)};
      using enum corncob::resources::radio_notice;
      for(auto const notice : {lost_presents, parked_saucer, presents_home, saucer_burst, errand_over}) {
        double const box_top{each.top + corncob::resources::read_radio_message(notice).border.top / 350.0 * each.height};
        check(guide.top >= each.top && guide.left >= each.left && guide.left + guide.width <= each.left + each.width && guide.top + guide.height <= box_top,
              std::format("without buttons a radio box covers a part of the guide, or the edge cuts it, on the {} of {}x{}", each.name, each.width, each.height));
      }
    }
  }
  // In a tablet's narrow window too, where its letters are smaller, and the actions may reach up beside it.
  for(double across{320}; across < 1000; across += 20) {
    for(double down{360}; down <= 1100; down += 20) {
      screen const window{"", across, down + 24, 0, 24, across, down, 2};
      auto const places{ios::lay_out_walk({0, 24, across, down})};
      auto const guide{guide_on(window, "TAKE THEM TO THE TREE", true)};
      for(auto const &place : {places.row[1], places.hint, places.plant, places.boom, places.fast}) {
        check(gap_between(guide, place, false) >= 0, std::format("a control is {:.1f} points into the guide in a window of {}x{}", -gap_between(guide, place, false), across, down));
      }
    }
  }
}

void check_windows() {
  /// In a narrow window of a tablet, where the controls may be over one another, FAST is on the screen, clear of the weapons and
  /// of the actions, and as large in flight as on foot. MORE's pop-out and the stick are clear of it too, but in the narrowest,
  /// where a thumb still has the stick by its middle
  auto clear_of{[](ios::menu_place const &place, double const cell, double const middle, std::size_t const count, ios::menu_place const &fast){
    auto const grid{ios::lay_out_grid(place, count, cell, 8, middle)};
    double const x{fast.left + fast.width / 2};
    double const y{fast.top + fast.height / 2};
    for(std::size_t index{0}; index < count; ++index) {
      auto const at{grid.place(index)};
      if(std::hypot(x - std::clamp(x, at.left, at.left + at.width), y - std::clamp(y, at.top, at.top + at.height)) < fast.width / 2 + 7.99) return false;
    }
    return true;
  }};
  for(double across{280}; across < 1000; across += 20) {
    for(double down{360}; down <= 1100; down += 20) {
      ios::menu_place const area{0, 24, across, down};
      screen const window{"", across, down + 24, 0, 24, across, down, 2};
      auto const walking{ios::lay_out_walk(area)};
      double const from_stick{gap_between(walking.fast, walking.stick, true)};
      check(from_stick > (across >= 370 ? 0 : 8 - walking.stick.width / 2), std::format("FAST is {:.0f} points from the stick's ring in a window of {}x{}", from_stick, across, down));
      for(bool const panel : {true, false}) {
        auto const flying{ios::lay_out_flight(area, panel ? std::optional{gauges_on(window)} : std::nullopt)};
        std::string const on{std::format(" in a window of {}x{}{}", across, down, panel ? "" : " without the gauges")};
        check(std::abs(flying.fast.width - walking.fast.width) <= 8, std::format("FAST is {:.0f} points in flight and {:.0f}{}", flying.fast.width, walking.fast.width, on));
        for(auto const &fast : {flying.fast, walking.fast}) {
          check(fast.left >= 0 && fast.top >= area.top && fast.left + fast.width <= across && fast.top + fast.height <= area.top + down, "FAST is off the screen" + on);
        }
        for(auto const &weapon : {flying.guns, flying.missile, flying.cannon, flying.bomb}) check(gap_between(flying.fast, weapon, true) >= 15.99, "FAST is near a weapon" + on);
        for(auto const &act : {walking.fire, walking.jump, walking.drop, walking.plant, walking.boom}) check(gap_between(walking.fast, act, true) >= 15.99, "FAST is near an action" + on);
        if(across >= 340) {
          check(clear_of(flying.between, flying.cell, flying.middle, 14, flying.fast), "the pop-out is over FAST" + on);
          check(clear_of(walking.between, walking.cell, walking.middle, 9, walking.fast), "the pop-out on foot is over FAST" + on);
        }
      }
    }
  }
}

void check_session() {
  /// The game's own throttle takes the slider's settings by the rules of its keys, and its weapons fire as many as are said
  /// to be ready
  corncob::resources::geometry_bank const geometry{corncob::resources::engine_data_asset(), false};
  auto fly{[&](uint16_t const throttle){
    auto flight{std::make_unique<game::session>(geometry, corncob::world::load_theatre("white_sands"))};
    corncob::maths::world_position aloft{flight->world().start};
    aloft.z += 300'000;
    flight->begin_scripted_flight(aloft, {.heading{0}, .pitch{0}, .roll{0}}, 5000, throttle, false, 7);
    return flight;
  }};
  auto const flown{fly(100)};
  auto &flight{*flown};
  for(unsigned int const setting : {101u, 137u, 200u, 199u, 63u, 21u, 20u, 200u}) {
    flight.set_throttle(setting);
    check(flight.craft().throttle == setting, std::format("the engine is at {}, not the slider's {}", flight.craft().throttle, setting));
  }
  flight.set_throttle(5);
  check(flight.craft().throttle == 20, "the slider takes the engine below idle");
  flight.set_throttle(4000);
  check(flight.craft().throttle == 200, "the slider takes the engine over full");
  flight.press(game::action::pause);
  flight.set_throttle(50);
  check(flight.craft().throttle == 200, "the slider moves a paused game's engine");
  flight.press(game::action::pause);
  flight.press(game::action::toggle_map);
  flight.set_throttle(50);
  check(flight.craft().throttle == 200, "the slider moves the engine under the map");
  game::session walking{geometry, corncob::world::load_theatre("white_sands")};
  auto const parked{walking.craft().throttle};
  walking.set_throttle(150);
  check(walking.craft().throttle == parked, "the slider moves the engine of an aircraft nobody flies");

  // Fired as fast as the game lets them go: as many as were ready before the first wait.
  struct weapon {
    std::string_view name;
    game::input_state input;
    unsigned int (*ready)(unsigned int);
    unsigned int game::weapon_supply::*heat;
    unsigned int cold;
    uint32_t game::sound_cues::*fired;
  };
  std::array<weapon, 2> const weapons{{{"missiles", {.weapons{.missile{true}}}, &ios::missiles_ready, &game::weapon_supply::missile_average, 5, &game::sound_cues::missiles},
                                       {"cannon rounds", {.weapons{.cannon{true}}}, &ios::rounds_ready, &game::weapon_supply::gun_average, 33, &game::sound_cues::gunshots}}};
  for(auto const &each : weapons) {
    auto const flying{fly(150)};
    auto &firing{*flying};
    double const step{1.0 / 60.0};
    double now{0};
    auto ready{[&]{return each.ready(firing.supply().*each.heat);}};
    check(ready() == each.cold, std::format("{} {} are ready from cold", ready(), each.name));
    unsigned int left{ready()};
    uint32_t shots{firing.sounds().*each.fired};
    uint32_t const before{shots};
    while(ready() != 0 && now < 30) {
      now += step;
      firing.update_frame(now, each.input, false);
      uint32_t const fired{firing.sounds().*each.fired - shots};
      shots += fired;
      left -= std::min(left, fired);
      check(ready() == left, std::format("{} {} are ready after {} fired, not {}", ready(), each.name, shots - before, left));
    }
    check(shots - before == each.cold, std::format("{} {} were fired, not the {} ready", shots - before, each.name, each.cold));
  }
  check(ios::missiles_ready(17) == 1 && ios::missiles_ready(18) == 0 && ios::missiles_ready(~0u) == 0 && ios::rounds_ready(33) == 1 && ios::rounds_ready(34) == 0 && ios::rounds_ready(~0u) == 0,
        "a weapon too hot is ready");
}

void check_stick() {
  /// The thumb stick: nothing until the thumb has moved, one of eight ways then, firm between two, and nothing near the middle
  auto const ways{[](ios::stick_push const &push){
    return std::format("{}{}{}{}", push.forward ? "f" : "", push.backward ? "b" : "", push.left ? "l" : "", push.right ? "r" : "");
  }};
  ios::thumb_stick stick;
  stick.measure(40);
  check(ways(stick.push()).empty() && !stick.centre() && !stick.release(0), "a stick nobody touches is pushed");
  check(stick.touch(100, 200, 1), "the stick takes no thumb");
  double now{1};
  auto to{[&](double const degrees, double const far){
    double const turn{degrees * std::acos(-1.0) / 180};
    stick.move(100 + far * std::cos(turn), 200 - far * std::sin(turn), now += 0.1);
    return ways(stick.push());
  }};
  for(int around{0}; around < 360; around += 15) check(to(around, 9.9).empty(), "a thumb that rests pushes the stick");
  check(to(90, 10.1) == "f" && to(90, 7.1) == "f" && to(90, 6.9).empty() && to(90, 9.9).empty(), "the stick isn't firm at its middle");
  // Up in the middle of its eighth, and past the next one's edge by more than a thumb trembles.
  check(to(90, 60) == "f" && to(90 - 22.5 - 5, 60) == "f" && to(90 - 22.5 - 7, 60) == "fr" && to(90 - 22.5 + 5, 60) == "fr" && to(90 - 22.5 + 7, 60) == "f", "the stick flickers between two ways");
  std::string_view constexpr meant[]{"r", "fr", "f", "fl", "l", "bl", "b", "br"};
  for(int eighth{0}; eighth < 17; ++eighth) check(to(eighth * 45, 25) == meant[eighth % 8], std::format("at {} degrees the stick is pushed {}", eighth * 45, ways(stick.push())));
  // The knob goes with the thumb, to the ring's edge.
  to(0, 25);
  check(std::abs(stick.knob().x - 25) < 1e-9 && std::abs(stick.knob().y) < 1e-9, "the knob isn't under the thumb");
  to(90, 400);
  check(std::abs(stick.knob().x) < 1e-6 && std::abs(stick.knob().y + 40) < 1e-6, "the knob leaves its ring");
  check(!stick.touch(5, 5, now) && ways(stick.push()) == "f", "a second thumb takes a stick that is pushed");
  double const nan{std::numeric_limits<double>::quiet_NaN()};
  stick.move(nan, 3, now);
  check(ways(stick.push()) == "f", "a place that is none moves the stick");
  check(stick.release(now).has_value() && ways(stick.push()).empty() && stick.knob().y == 0, "let go of, it is pushed still");
  check(!stick.touch(nan, 3, now) && !stick.touched(), "a place that is none is on the stick");
  // What the session is told.
  stick.touch(0, 0, 10);
  stick.move(0, -30, 10.5);
  stick.move(30, -30, 12);
  stick.move(30, 0, 13);
  stick.move(0, 1, 13.25);
  check(ios::describe(*stick.release(14)) == "control=stick forward=2.50 back=0.00 left=0.00 right=1.25 held=4.000", "the push is told wrongly");
  check(stick.touch(0, 0, 20) && stick.touch(50, 50, 21) && stick.centre()->x == 50, "a thumb that only rests keeps the next off");
}

void check_look() {
  /// The picture under a finger: as many degrees as points, the same both ways, and the first finger to move alone
  ios::look_slider look;
  look.measure(900);                                                           // 0.3 degrees a point.
  look.touch(1, 100, 100, 0);
  look.move(1, 106, 100);
  check(!look.dragging() && look.take().right == 0, "a finger that rests drags");
  look.move(1, 116, 100);
  check(look.dragging() && std::abs(look.take().right - 3) < 1e-9 && look.take().right == 0, "ten points past the slop aren't three degrees, once");
  look.move(1, 116, 80);
  look.move(1, 106, 90);
  auto const both{look.take()};
  check(std::abs(both.up - 3) < 1e-9 && std::abs(both.right + 3) < 1e-9, "up isn't up, or left isn't left");
  look.move(1, std::numeric_limits<double>::quiet_NaN(), 0);
  check(look.take().right == 0, "a place that is none turns the view");
  look.touch(2, 500, 100, 1);
  look.move(2, 700, 100);
  check(look.take().right == 0, "a second finger turns the view");
  auto const ended{look.release(1, 2)};
  check(ended && ios::describe(*ended) == "control=drag left=3 right=3 up=6 down=3 held=2.000", "the drag is told wrongly: " + (ended ? ios::describe(*ended) : ""));
  look.move(2, 700, 104);
  check(!look.dragging(), "the second finger drags without having moved since");
  look.move(2, 700, 116);
  check(std::abs(look.take().up + 3) < 1e-9, "the second finger doesn't go on from where it was");
  look.move(2, 700, 126);
  check(look.release_all(3).size() == 1 && !look.dragging() && std::abs(look.take().up + 3) < 1e-9, "what a lifted finger had moved by then is lost");
  look.touch(3, 0, 0, 3);
  check(!look.release(3, 4) && !look.release(9, 4), "a finger that never dragged is told of");
  // A screen of no size, or of none that is known.
  for(double const width : {0.0, -5.0, std::numeric_limits<double>::infinity()}) {
    look.measure(width);
    look.touch(1, 0, 0, 5);
    look.move(1, 100, 0);
    check(std::isfinite(look.take().right), "a drag on no screen turns the view by no number");
    look.release(1, 6);
  }
}

} // anonymous namespace

int main() {
  check_touch();
  check_mapping();
  check_brakes();
  check_steering();
  check_lost();
  check_record();
  check_others();
  check_rudder();
  check_odd();
  check_fuzz();
  check_layouts();
  check_walk_layouts();
  check_guide();
  check_windows();
  check_session();
  check_stick();
  check_look();
  if(failures == 0) std::cout << "the flight controls: all checks passed\n";
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
