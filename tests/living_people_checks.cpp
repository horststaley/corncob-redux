#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "graphics/depth_raster.h"
#include "graphics/full_colour.h"
#include "graphics/living_people.h"
#include "graphics/scene.h"
#include "render/palette.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

double constexpr pi{std::numbers::pi};

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool same_colour(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

bool near(graphics::view_point const &a, graphics::view_point const &b, double const tolerance = 1e-9) {
  return (a - b).length() <= tolerance;
}

void preference_checks(std::filesystem::path const &scratch) {
  /// The setting is off by default with the CPU renderer, saves with the other display settings and toggles from Options
  require(!game::preferences{}.scene.living_people, "living people is not off by default with the cpu");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nrunway_detail 1\nhaze 1\nsun_lighting 1\nsmooth_edges 1\nglow 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.living_people, "an older settings file turned living people on");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  for(unsigned int n{0}; n != 9; ++n) front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.living_people && game::preferences::load(scratch / "redux.cfg").scene.living_people,
          "Options did not turn living people on and save it");
  auto const &scene{front.options().scene};
  require(!scene.haze && !scene.sun_lighting && !scene.smooth_edges && !scene.runway_detail && !scene.glow, "the living people option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.living_people && !game::preferences::load(scratch / "redux.cfg").scene.living_people, "Options did not turn living people off again");
  for(unsigned int n{0}; n != 9; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

// Every corner of a figure's panels, its canopy's among them, and its head's top and bottom.
std::vector<graphics::view_point> corners(graphics::figure_shapes const &shapes) {
  std::vector<graphics::view_point> result;
  for(auto const &panel : shapes.panels) result.insert(result.end(), panel.corners.begin(), panel.corners.end());
  result.push_back(shapes.head.centre + graphics::view_point{0, 0, shapes.head.diameter * 0.5});
  result.push_back(shapes.head.centre - graphics::view_point{0, 0, shapes.head.diameter * 0.5});
  return result;
}
double lowest(graphics::figure_shapes const &shapes) {
  double result{std::numeric_limits<double>::infinity()};
  for(auto const &p : corners(shapes)) result = std::min(result, p.z);
  return result;
}
double highest(graphics::figure_shapes const &shapes) {
  double result{-std::numeric_limits<double>::infinity()};
  for(auto const &p : corners(shapes)) result = std::max(result, p.z);
  return result;
}
double widest(graphics::figure_shapes const &shapes) {
  double result{0};
  for(auto const &p : corners(shapes)) result = std::max(result, std::abs(p.y));
  return result;
}

void pose_checks() {
  /// Poses follow the crew's authored outline, flat as it is: arms out level, the gesture's forearm raised with its hand
  /// and finger, feet on the ground
  graphics::figure_colours const colours{.shirt{0x6d15}, .trousers{0x6d13}};
  auto const standing{graphics::pose(graphics::crew_standing())};
  require(near(standing.arms[0].upper, {0, 1, 0}) && near(standing.arms[1].upper, {0, -1, 0}), "the crew's arms are not held out level");
  require(near(standing.legs[0].upper, {0, 0, -1}) && near(standing.legs[1].lower, {0, 0, -1}), "the crew's legs do not hang straight");
  auto const gesture{graphics::pose(graphics::crew_gesture())};
  require(near(gesture.arms[0].upper, {0, 1, 0}) && near(gesture.arms[0].lower, {0, 0, 1}), "the gesture's forearm is not raised");
  require(near(gesture.arms[1].lower, {0, -1, 0}), "the gesture moved the other arm");
  // The authored crew reach 200 to each side and stand 280 tall.
  auto const crew{graphics::build_figure(standing, 0, colours)};
  require(std::abs(lowest(crew)) < 1e-9, "the standing crew do not stand on the ground");
  require(std::abs(highest(crew) - 280) < 1e-9, "the crew are not as tall as their authored model");
  require(widest(crew) > 195 && widest(crew) < 225, "the crew's arms do not reach as far as their authored model");
  require(highest(graphics::build_figure(gesture, 0, colours)) > 280, "the gesture's hand is not above the head");
  require(crew.marks.size() == 2 && crew.strokes.size() == 2, "the crew lost their eyes, mouth or belt");
  require(std::ranges::all_of(corners(crew), [](graphics::view_point const &p){return std::abs(p.x) < 1e-9;}), "the standing crew are not flat");
  // Seen face on, the standing crew cover the authored outline: the shirt and arms, the trousers and the notch between the legs.
  auto covers{[](graphics::figure_shapes const &shapes, double const y, double const z){
    return std::ranges::any_of(shapes.panels, [&](graphics::figure_panel const &panel){
      bool inside{true};
      for(size_t i{0}; i != panel.corners.size(); ++i) {
        auto const &a{panel.corners[i]};
        auto const &b{panel.corners[(i + 1) % panel.corners.size()]};
        double const cross{(b.y - a.y) * (z - a.z) - (b.z - a.z) * (y - a.y)};
        inside = inside && cross >= -1e-9;
      }
      bool reversed{true};
      for(size_t i{0}; i != panel.corners.size(); ++i) {
        auto const &a{panel.corners[i]};
        auto const &b{panel.corners[(i + 1) % panel.corners.size()]};
        reversed = reversed && (b.y - a.y) * (z - a.z) - (b.z - a.z) * (y - a.y) <= 1e-9;
      }
      return inside || reversed;
    });
  }};
  for(auto const &[y, z] : {std::pair{190.0, 220.0}, std::pair{-190.0, 220.0}, std::pair{0.0, 180.0}, std::pair{40.0, 10.0}, std::pair{-40.0, 10.0},
                            std::pair{50.0, 110.0}, std::pair{-50.0, 110.0}}) {
    require(covers(crew, y, z), "the standing crew do not cover their authored outline");
  }
  for(auto const &[y, z] : {std::pair{0.0, 40.0}, std::pair{0.0, 90.0}, std::pair{100.0, 180.0}, std::pair{100.0, 250.0}, std::pair{210.0, 220.0}}) {
    require(!covers(crew, y, z), "the standing crew reach outside their authored outline");
  }
  // The gesture's raised forearm stands where the authored gesture's does, its hand and finger above it in skin.
  auto const gesturing{graphics::build_figure(gesture, 0, colours)};
  require(covers(gesturing, 120, 250) && covers(gesturing, 120, 285) && covers(gesturing, 137, 203) && !covers(gesturing, 120, 300)
            && !covers(gesturing, 145, 220) && !covers(gesturing, 125, 195), "the gesture's forearm is not where the authored gesture's is");
  // An unbent arm held level or dipped never rises above the shoulders, and a bent one fills the outside of its elbow.
  for(double const spread : {pi / 2 - 0.4, pi / 2 - 0.15, pi / 2}) {
    auto angles{graphics::crew_standing()};
    for(auto &arm : angles.arms) arm.spread = spread;
    for(auto const &panel : graphics::build_figure(graphics::pose(angles), 0, colours).panels) {
      for(auto const &corner : panel.corners) {
        require(panel.colour != colours.shirt || corner.z <= 240 + 1e-9, "a dipped arm rose above the shoulders");
      }
    }
  }
  for(double const bend : {0.3, 0.8, 1.2, pi / 2}) {
    auto angles{graphics::crew_standing()};
    angles.arms[0].bend = bend;
    auto const posed{graphics::pose(angles)};
    auto const &arm{posed.arms[0]};
    auto const elbow{graphics::view_point{0, 60, 220} + arm.upper * 60};
    auto const outside{(arm.upper - arm.lower) / (arm.upper - arm.lower).length()};
    auto const corner{elbow + outside * (0.95 * 20 / std::cos(bend / 2))};
    require(covers(graphics::build_figure(posed, 0, colours), corner.y, corner.z), "a bent elbow leaves a notch on its outside");
  }
  // Seen from the front, every joint is whole in every pose the figure takes: a disc about each hip, knee, shoulder and
  // elbow is covered, with no wedge open between a piece and the next, whichever way they turn.
  std::vector<graphics::body_angles> poses{graphics::crew_standing(), graphics::crew_gesture(), graphics::airborne(4000, false),
                                           graphics::airborne(-4000, false), graphics::airborne(0, true)};
  for(unsigned int step{0}; step != 8; ++step) {
    poses.push_back(graphics::crew_waving(step / 8.0));
    poses.push_back(graphics::walking(step / 8.0, 1));
    poses.push_back(graphics::blend(graphics::airborne(4000, false), graphics::airborne(-4000, false), step / 8.0));
  }
  for(auto angles : poses) {
    angles.lean = 0;
    angles.tilt = 0;
    auto const posed{graphics::pose(angles)};
    auto const shapes{graphics::build_figure(posed, 0, colours)};
    // The figure rests on its lowest point; the first trousers panel's top corner is at the belt.
    double const rest{shapes.panels.front().corners[2].z - 120};
    for(unsigned int side{0}; side != 2; ++side) {
      double const sign{side == 0 ? 1.0 : -1.0};
      graphics::view_point const hip{0, sign * 40, 80 + rest};
      graphics::view_point const shoulder{0, sign * 60, 220 + rest};
      auto const &leg{posed.legs[side]};
      auto const &arm{posed.arms[side]};
      // How far a piece reaches from its joint seen from the front: a shin folded back towards you looks short.
      auto reach{[](graphics::view_point const &direction, double const length){return length * std::hypot(direction.y, direction.z);}};
      struct joint_seen {
        graphics::view_point at;
        double reach;
      };
      for(auto const &joint : std::array{
            joint_seen{graphics::view_point{hip}, reach(leg.upper, 40)},
            joint_seen{hip + leg.upper * 40, std::min(reach(leg.upper, 40), reach(leg.lower, 40))},
            joint_seen{graphics::view_point{shoulder}, reach(arm.upper, 60)},
            joint_seen{shoulder + arm.upper * 60, std::min(reach(arm.upper, 60), reach(arm.lower, 40))},
          }) {
        for(unsigned int around{0}; around != 24; ++around) {
          double const angle{around * pi / 12};
          for(double const radius : {6.0, 12.0, 17.0}) {
            require(radius >= joint.reach || covers(shapes, joint.at.y + radius * std::cos(angle), joint.at.z + radius * std::sin(angle)),
                    "a joint opened a gap");
          }
        }
      }
    }
  }
  require(std::ranges::count_if(gesturing.panels, [](graphics::figure_panel const &panel){return panel.colour == 7;}) == 2
            && std::ranges::none_of(crew.panels, [](graphics::figure_panel const &panel){return panel.colour == 7;}),
          "only the gesture has a hand and finger");
  // The pilot's head, seen from behind, has no face.
  auto const pilot{graphics::build_figure(standing, 0, {.shirt{12}, .trousers{0x6d13}, .face{false}})};
  require(pilot.marks.empty() && pilot.strokes.size() == 1 && !pilot.strokes.front().on_head, "the pilot has a face");

  // A heading turns the whole figure about its feet.
  auto const turned{graphics::build_figure(standing, pi / 2, colours)};
  require(std::abs(lowest(turned)) < 1e-9, "a heading lifted the figure");
  for(size_t i{0}; i != crew.panels.size(); ++i) {
    auto const &a{crew.panels[i].corners[0]};
    require(near(turned.panels[i].corners[0], {-a.y, a.x, a.z}, 1e-9), "a heading did not turn every panel");
  }

  // Through a stride, the legs alternate, the arms stay out and dip as their own leg swings forward, and the lower foot
  // stays on the ground.
  for(unsigned int step{0}; step != 32; ++step) {
    double const phase{step / 32.0};
    auto const angles{graphics::walking(phase, 1)};
    require(std::abs(angles.legs[0].swing + angles.legs[1].swing) < 1e-12, "the legs do not alternate");
    require((angles.arms[0].spread - angles.arms[1].spread) * angles.legs[0].swing <= 1e-12, "an arm rises with its own leg");
    require(std::ranges::all_of(angles.arms, [](graphics::limb_angles const &arm){return std::abs(arm.spread - pi / 2) < 0.45 && arm.bend == 0;}),
            "the arms do not stay out");
    auto const runner{graphics::build_figure(graphics::pose(angles), 0, colours)};
    require(std::abs(lowest(runner)) < 1e-9, "a striding foot left the ground or sank into it");
  }
  require(graphics::walking(0.25, 1).legs[0].swing > 0.5, "a full stride barely moves the legs");
  require(graphics::walking(0.25, 1).arms[1].spread - graphics::walking(0.25, 1).arms[0].spread > 0.4, "a full stride barely moves the arms");
  auto const still{graphics::walking(0.25, 0)};
  for(auto const &leg : still.legs) require(leg.swing == 0, "a pilot standing still moved a leg");
  for(auto const &arm : still.arms) require(arm.spread == pi / 2, "a pilot standing still does not hold their arms out level");
  require(graphics::stride_length() > 600 && graphics::stride_length() < 800, "the stride is not a sprinter's two and a half heights");

  // Off the ground: tucked rising, spread falling, and a parachute's canopy above the head, swinging forward.
  auto const rising{graphics::airborne(2000, false)};
  auto const falling{graphics::airborne(-4000, false)};
  require(rising.legs[0].bend > falling.legs[0].bend && falling.legs[0].spread > rising.legs[0].spread, "the pilot does not tuck rising and spread falling");
  auto const holding{graphics::pose(graphics::airborne(-900, true))};
  auto const hanging{graphics::build_figure(holding, 0, colours, 0.0)};
  auto const body{graphics::build_figure(holding, 0, colours)};
  require(hanging.panels.size() == body.panels.size() + 24 && hanging.strokes.size() == body.strokes.size() + 12, "the canopy lacks its gores or cords");
  require(highest(hanging) > 700, "the canopy is not above the pilot");
  require(highest(body) < 500, "a figure without a parachute has a canopy");
  auto const swung{graphics::build_figure(holding, 0, colours, 0.3)};
  require(swung.panels.back().corners[0].x > hanging.panels.back().corners[0].x + 50, "the canopy did not swing forward");

  // Blends run from one pose to the other, and idle sway stays slight and continuous across the timer's wrap.
  auto const mixed{graphics::blend(graphics::crew_standing(), graphics::crew_gesture(), 0.5)};
  require(std::abs(mixed.arms[0].bend - pi / 4) < 1e-12 && graphics::blend(graphics::crew_standing(), graphics::crew_gesture(), 1).arms[0].bend == pi / 2,
          "a blend does not run between its poses");
  auto const before{graphics::idle(graphics::crew_standing(), 65'535, 7)};
  auto const after{graphics::idle(graphics::crew_standing(), 0, 7)};
  require(std::abs(before.tilt - after.tilt) < 1e-3 && std::abs(before.head_turn - after.head_turn) < 1e-3, "idle sway jumps when the timer wraps");
  for(unsigned int timer{0}; timer < 65'536; timer += 997) {
    auto const sway{graphics::idle(graphics::crew_standing(), static_cast<uint16_t>(timer), 7)};
    require(std::abs(sway.tilt) <= 0.03 && std::abs(sway.lean) <= 0.02 && std::abs(sway.head_turn) <= 0.15, "idle sway is not slight");
  }
  require(graphics::idle(graphics::crew_standing(), 1000, 7).tilt != graphics::idle(graphics::crew_standing(), 1000, 8).tilt, "everyone sways in step");
}

void attention_checks() {
  /// Crew turn towards a nearby player, gesture by the contact range, and wave aircraft in near a runway
  maths::world_position const crew{0, 0, 0};
  auto walker{[](int32_t const x){return graphics::player_presence{.position{x, 0, 720}, .on_foot{true}};}};
  require(graphics::notice(crew, walker(10'000), false).turn == 0 && graphics::notice(crew, walker(10'000), false).gesture == 0, "crew noticed a distant pilot");
  // The game turns the gesture on 20 metres from the pilot's eye, 7.2 metres up; it is whole by then.
  int32_t const contact{static_cast<int32_t>(std::sqrt(2000.0 * 2000.0 - 720.0 * 720.0))};
  require(graphics::notice(crew, walker(contact), false).gesture == 1 && graphics::notice(crew, walker(contact), false).turn == 1, "the gesture is not whole by the contact range");
  require(graphics::notice(crew, walker(contact + 40), false).gesture < 1, "the gesture is whole outside the contact range");
  // A pilot falling or under a parachute 300 metres overhead is not noticed.
  graphics::player_presence const overhead{.position{500, 0, 30'000}, .on_foot{true}};
  require(graphics::notice(crew, overhead, false).turn == 0 && graphics::notice(crew, overhead, false).gesture == 0, "crew noticed a pilot far overhead");
  double previous{0};
  for(int32_t x{6000}; x >= 1500; x -= 50) {
    auto const attention{graphics::notice(crew, walker(x), false)};
    require(attention.gesture >= previous && attention.gesture - previous < 0.05, "the gesture does not rise smoothly as the pilot approaches");
    previous = attention.gesture;
  }
  auto const beside{graphics::notice(crew, graphics::player_presence{.position{0, 2000, 720}, .on_foot{true}}, false)};
  require(std::abs(beside.heading - pi / 2) < 1e-12, "the crew do not turn towards the pilot");
  graphics::player_presence const approach{.position{-60'000, 0, 5000}};
  require(graphics::notice(crew, approach, true).wave > 0.9 && graphics::notice(crew, approach, false).wave == 0, "only crew near the runway wave");
  require(graphics::notice(crew, graphics::player_presence{.position{-60'000, 0, 40'000}}, true).wave == 0, "crew waved in an aircraft flying high");
  require(graphics::notice(crew, approach, false).gesture == 0, "an aircraft made the crew gesture");
  require(graphics::notice(crew, graphics::player_presence{.position{-200'000, 0, 5000}}, true).turn == 0, "crew turned towards a distant aircraft");

  // A drawn heading turns from where it was drawn: towards the player as far as their attention draws it, back towards
  // its rest for the rest, the short way for a flat figure, at no more than half a turn a second; with no time gone it
  // stays put.
  double constexpr ticks_per_second{1193182.0 / 1024.0};
  graphics::crew_turn turning{.heading{0}, .timer{100}};
  require(turning.follow(0, 1.0, 1, 100) == 0, "a heading moved with no time gone");
  double const step{turning.follow(0, 1.0, 1, 100 + 117)};
  require(std::abs(step - pi * 117 / ticks_per_second) < 1e-12, "a heading turned faster or slower than half a turn a second");
  require(std::abs(turning.follow(0, 1.0, 1, 100 + 117 + 5'000) - 1.0) < 1e-9, "a heading did not settle facing the player");
  require(std::abs(turning.follow(0, 1.0, 0.5, 100 + 117 + 10'000) - 0.5) < 1e-9, "a heading did not settle half way to the player");
  require(std::abs(turning.follow(0, 1.0, 0, 100 + 117 + 15'000)) < 1e-9, "a heading did not settle back at rest");
  // Left turned half way round, a figure goes back to its own heading, not the mirrored one.
  graphics::crew_turn mirrored{.heading{pi - 0.2}, .timer{0}};
  require(std::abs(mirrored.follow(0, 0, 0, 10'000)) < 1e-9, "a figure came to rest mirrored");
  // A player behind a figure stands on its rest's line, so frame by frame it settles on that line from wherever it was
  // turned, never held across it where the two pulls would meet.
  for(double const attention : {0.25, 0.5, 0.75}) {
    for(double const from : {pi / 2 - 0.1, pi / 2, pi / 2 + 0.1, 3 * pi / 4}) {
      graphics::crew_turn crossed{.heading{from}, .timer{0}};
      for(uint16_t now{19}; now < 19 * 600; now = static_cast<uint16_t>(now + 19)) crossed.follow(0, pi, attention, now);
      require(std::abs(std::remainder(crossed.heading, pi)) < 1e-6, "a figure was held off the line of its rest and the player");
    }
  }
  // The player behind a flat figure is in front of it too; three quarters of a turn away is a quarter turn back.
  graphics::crew_turn behind{.heading{0}, .timer{0}};
  require(behind.follow(0, pi, 1, 5'000) == 0, "a figure turned round to face a player behind it");
  graphics::crew_turn other{.heading{0}, .timer{65'500}};
  require(other.follow(0, 3 * pi / 2 + 0.1, 1, 30) < 0, "a heading turned the long way round");
  require(std::abs(std::remainder(other.follow(0, 3 * pi / 2 + 0.1, 1, 5'000) - (pi / 2 + 0.1), pi)) < 1e-9, "a heading did not settle, across the timer's wrap");
  // A player walking past a crew member's side, half noticed, is followed smoothly: where the figure means to face does
  // not jump as they cross the side line.
  graphics::crew_turn passing{.heading{0.6}, .timer{0}};
  uint16_t now{0};
  for(unsigned int frame{0}; frame != 600; ++frame) {
    now = static_cast<uint16_t>(now + 19);
    double const bearing{pi / 2 - 0.3 + 0.6 * frame / 600};
    double const before{passing.heading};
    passing.follow(0, bearing, 0.5, now);
    require(std::abs(passing.heading - before) < 0.01, "a figure spun as the player passed its side");
  }
}

void stride_checks() {
  /// The stride's phase follows the distance walked, forwards or back, and eases in and out with walking
  graphics::stride_state stride;
  stride.advance({0, 0, 720}, 0, true, 100);
  require(stride.phase == 0.25 && stride.amplitude == 1, "a walking pilot does not start mid-stride");
  // World centimetres are halved in model units: a stride's length in centimetres is half a stride.
  stride.advance({static_cast<int32_t>(graphics::stride_length()), 0, 720}, 0, true, 110);
  require(std::abs(stride.phase - 0.75) < 1e-12, "the phase does not follow the distance walked");
  stride.advance({0, 0, 720}, 0, true, 120);
  require(std::abs(stride.phase - 0.25) < 1e-12, "walking back does not reverse the phase");
  // Fast-forwarded accelerated walking can cover 72.7 metres between frames; the stride still follows it.
  stride.advance({7270, 0, 720}, 0, true, 125);
  require(std::abs(stride.phase - (0.25 + 7270 * 0.5 / graphics::stride_length() - std::floor(0.25 + 7270 * 0.5 / graphics::stride_length()))) < 1e-9, "a long frame froze the stride");
  stride.advance({1'000'000, 0, 720}, 0, true, 130);
  require(stride.phase >= 0 && stride.phase < 1, "a move left the phase outside a stride");
  stride.advance({1'000'000, 0, 720}, 0, false, 280);
  require(std::abs(stride.amplitude - 0.5) < 1e-12, "the stride does not ease out");
  stride.advance({1'000'000, 0, 720}, 0, false, 600);
  require(stride.amplitude == 0, "the stride does not come to rest");
  stride.advance({1'000'000, 0, 720}, 0, false, 600);
  require(stride.amplitude == 0, "a paused frame changed the stride");
  stride.reset();
  stride.advance({0, 0, 720}, 0, false, 0);
  require(stride.amplitude == 0 && stride.phase == 0.25, "a pilot standing still starts mid-stride");
}

struct rendered {
  render::framebuffer output;
  graphics::indexed_framebuffer indexed;
};

rendered render_with(world::theatre const &theatre, graphics::camera const &eye, graphics::scene_settings settings,
                     render::video_mode const video = render::video_mode::ega) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  settings.resolution = {1280, 700};
  graphics::scene_renderer renderer{geometry, cockpit, video};
  renderer.configure(settings);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  rendered result;
  // Two frames, so that a change to the renderer's own random stream would show in the second.
  for(unsigned int frame{0}; frame != 2; ++frame) renderer.render(theatre, eye, frame, 0, random, result.output);
  result.indexed = renderer.indexed_frame();
  return result;
}

void rendering_checks() {
  /// Only people change: a view without crew, the shot pose and the map draw as before
  auto const theatre{world::load_theatre("white_sands")};
  // GEN-21's short-final camera, which looks along the runway past its crew.
  graphics::camera eye{
    .position{-510'000, -8000, 5000},
    .attitude{.heading{32'768}, .pitch{static_cast<maths::angle>(119)}, .roll{0}},
    .player{graphics::player_presence{.position{-510'000, -8000, 5000}}},
  };
  auto without_crew{theatre};
  std::erase_if(without_crew.objects, [](world::placed_object const &object){return object.type == world::object_type::ground_crew;});
  auto shot{theatre};
  for(auto &object : shot.objects) {
    if(object.type == world::object_type::ground_crew) object.pose = world::model_pose::shot;
  }
  for(auto const &[haze, lighting] : {std::pair{false, false}, std::pair{true, true}}) {
    graphics::scene_settings off;
    off.haze = haze;
    off.sun_lighting = off.smooth_edges = lighting;
    auto on{off};
    on.living_people = true;
    require(std::ranges::equal(render_with(without_crew, eye, off).output.pixels, render_with(without_crew, eye, on).output.pixels, same_colour),
            "living people changed a view without people");
    require(std::ranges::equal(render_with(shot, eye, off).output.pixels, render_with(shot, eye, on).output.pixels, same_colour),
            "living people changed the shot pose");
    auto const plain{render_with(theatre, eye, off)};
    auto const living{render_with(theatre, eye, on)};
    unsigned int changed{0};
    for(size_t i{0}; i != plain.output.pixels.size(); ++i) changed += same_colour(plain.output.pixels[i], living.output.pixels[i]) ? 0u : 1u;
    std::cout << "White Sands short final" << (haze ? " with haze, sun lighting and smooth edges" : "") << ": " << changed << " pixels changed\n";
    require(changed > 50, "living people drew no crew");
    // The figures are recorded and drawn in bands like every model: one thread and several draw the same frame, close up too.
    graphics::camera close{
      .position{-569'000, -6000, 800},
      .attitude{.heading{static_cast<maths::angle>(39'151)}, .pitch{static_cast<maths::angle>(1438)}, .roll{0}},
      .player{graphics::player_presence{.position{-569'000, -6000, 800}}},
    };
    for(auto const &camera : {eye, close}) {
      auto single{on};
      single.render_threads = 1;
      auto several{on};
      several.render_threads = 5;
      auto const one{render_with(theatre, camera, single)};
      auto const five{render_with(theatre, camera, several)};
      require(std::ranges::equal(one.output.pixels, five.output.pixels, same_colour) && one.indexed.pixels == five.indexed.pixels,
              "living people drew differently on several threads");
    }
    graphics::camera map{eye};
    map.map_mode = true;
    map.cockpit = false;
    map.position.z = 3'000'000;
    map.attitude.pitch = 16'384;
    require(std::ranges::equal(render_with(theatre, map, off).output.pixels, render_with(theatre, map, on).output.pixels, same_colour), "living people changed the map");
  }
  graphics::scene_settings mono;
  mono.living_people = mono.sun_lighting = true;
  auto const grey{render_with(theatre, eye, mono, render::video_mode::hercules)};
  require(std::ranges::all_of(grey.output.pixels, [](auto const &p){return p.red == p.green && p.green == p.blue;}), "the monochrome display showed colour");
}

bool same_angles(maths::angles const &a, maths::angles const &b) {
  return a.heading == b.heading && a.pitch == b.pitch && a.roll == b.roll;
}

bool same_simulation(game::session &a, game::session &b) {
  bool const objects{std::ranges::equal(a.world().objects, b.world().objects, [](world::placed_object const &p, world::placed_object const &q){
    return p.position == q.position && same_angles(p.attitude, q.attitude) && p.velocity == q.velocity && p.type == q.type && p.flags == q.flags
      && p.timer == q.timer && p.health == q.health && p.pose == q.pose && p.collision_extents == q.collision_extents;
  })};
  auto const &x{a.pilot()};
  auto const &y{b.pilot()};
  bool const pilot{x.position == y.position && same_angles(x.attitude, y.attitude) && x.velocity == y.velocity && x.standing == y.standing
    && x.parachute == y.parachute};
  return objects && pilot && a.player() == b.player() && a.random_stream().seed() == b.random_stream().seed() && a.timer() == b.timer()
    && a.frame_number() == b.frame_number() && a.results().encode() == b.results().encode() && a.finished() == b.finished()
    && a.message() == b.message();
}

void simulation_checks() {
  /// Drawing every step with living people leaves a pilot's walk up to the crew, their gesture and a jump exactly as without it
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const source{world::load_theatre("white_sands")};
  auto const crew{std::ranges::find_if(source.objects, [](auto const &object){
    return object.type == world::object_type::ground_crew && (object.flags & 0x1800u) == 0 && object.position.z == 0;
  })};
  require(crew != source.objects.end(), "White Sands has no ordinary crew on the ground");
  auto const crew_index{static_cast<size_t>(crew - source.objects.begin())};
  auto theatre{[&]{
    auto result{source};
    // The pilot starts 3000 south of the stored start, facing their starting heading; put them 80 metres from the
    // crew along it.
    double const heading{std::bit_cast<int16_t>(static_cast<uint16_t>(-8000)) * 2 * pi / 65536};
    result.start = maths::world_position{
      static_cast<int32_t>(crew->position.x - 8000 * std::cos(heading)),
      static_cast<int32_t>(crew->position.y - 8000 * std::sin(heading) + 3000),
      720,
    };
    return result;
  }};
  game::session plain{geometry, theatre()};
  game::session living{geometry, theatre()};
  plain.press(game::action::third_person);
  living.press(game::action::third_person);
  graphics::scene_settings settings;
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.living_people = true;
  settings.sun_lighting = true;
  graphics::scene_renderer living_renderer{geometry, cockpit};
  living_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  living_renderer.initialise(living.camera().position, living.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer living_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_living{[&]{draw(living, living_renderer, living_frame);}};
  unsigned int differing_frames{0};
  auto step{[&](game::input_state const &input){
    plain.advance(input, std::function_ref<void()>{draw_plain});
    living.advance(input, std::function_ref<void()>{draw_living});
    require(same_simulation(plain, living), "living people changed the simulation");
    if(!std::ranges::equal(plain_frame.pixels, living_frame.pixels, same_colour)) ++differing_frames;
  }};
  unsigned int steps{0};
  for(; steps != 600 && plain.world().objects[crew_index].pose != world::model_pose::gesture; ++steps) step({.walk_forward{true}});
  require(plain.world().objects[crew_index].pose == world::model_pose::gesture, "the pilot never reached the crew");
  for(unsigned int n{0}; n != 30; ++n) step({});
  bool jumped{false};
  for(unsigned int n{0}; n != 60; ++n) {
    step({.jump{n < 2}});
    jumped = jumped || !plain.pilot().standing;
  }
  std::cout << "White Sands walk to the crew: " << steps << " steps, " << differing_frames << " differing frames\n";
  require(jumped, "the pilot never left the ground");
  require(differing_frames > steps, "living people drew no pilot or crew on the walk");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"scratch directory required"};
  std::filesystem::path const scratch{argv[1]};
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  preference_checks(scratch);
  pose_checks();
  attention_checks();
  stride_checks();
  rendering_checks();
  simulation_checks();
  std::filesystem::remove_all(scratch);
  std::cout << "Living people settings, poses, attention, stride, rendering and unchanged simulation checks passed\n";
  return EXIT_SUCCESS;
}
