#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
#include "game/preferences.h"
#include "game/session.h"
#include "maths/continuous.h"
#include "resources/assets.h"
#include "resources/replacement_models.h"
#include "world/theatre_catalog.h"

namespace {
namespace g = corncob::game;
namespace w = corncob::world;
namespace m = corncob::maths;
namespace gr = corncob::graphics;
namespace r = corncob::resources;

void require(bool value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool in_box(r::model_bounds const &bounds, vec3<double> const &local, double const margin = 0) {
  bool result{true};
  for(unsigned int axis{0}; axis != 3; ++axis) result = result && local[axis] > bounds.low[axis] - margin && local[axis] < bounds.high[axis] + margin;
  return result;
}

vec3<double> model_local(r::geometry_bank const &geometry, w::placed_object const &object, m::world_position const &position) {
  /// A world position in a model's own axes and units, as the renderer turns and halves it
  auto const offset{vec3<double>{position} - vec3<double>{object.position}};
  if(geometry.definition(object.type).rotate_below_tier == 0) return offset * 0.5;
  auto const inverse{m::make_inverse_rotation(object.attitude)};
  return m::real_rotation{{vec3<double>{inverse.rows[0]}, vec3<double>{inverse.rows[1]}, vec3<double>{inverse.rows[2]}}}.inverse(offset) / 65536.0;
}

void equivalent(g::session &a, g::session &b) {
  require(w::encode_theatre(a.snapshot()) == w::encode_theatre(b.snapshot()), "camera choice changed the saved world");
  require(a.player() == b.player() && a.pilot().position == b.pilot().position && a.craft().position == b.craft().position
    && a.craft().velocity == b.craft().velocity, "camera choice changed player motion");
  require(a.random_stream().seed() == b.random_stream().seed() && a.timer() == b.timer()
    && a.results().encode() == b.results().encode(), "camera choice changed simulation timing, randomness or mission results");
}

void simulation_checks(r::geometry_bank const &geometry) {
  // Include live actors, weapon fire and repeated view changes: the new display
  // position must not feed back into any of the original proximity mechanisms.
  auto theatre{w::load_theatre("morning")};
  g::session first{geometry, theatre, true};
  g::session third{geometry, theatre, true};
  first.set_invincible(true);
  third.set_invincible(true);
  third.press(g::action::third_person);
  auto const original{first.camera()};
  auto const chase{third.render_camera()};
  require(chase.external && chase.subject && chase.subject->type == w::object_type::aircraft, "F7 did not show the occupied aircraft");
  require(!chase.cockpit && !chase.rear_view && chase.position != original.position, "F7 retained a cockpit or failed to offset the camera");
  require(third.camera().position == original.position, "chase view moved the logical observer");
  require(chase.subject->attitude.heading == first.craft().attitude.heading && chase.subject->attitude.pitch == first.craft().attitude.pitch, "chase aircraft lost its parked attitude");
  require(chase.position.z >= 200, "parked chase camera went underground");
  auto const world_before{w::encode_theatre(third.world())};
  for(unsigned int i{0}; i < 10; ++i) static_cast<void>(third.render_camera());
  require(w::encode_theatre(third.world()) == world_before, "render camera inserted its player model into the simulation");
  third.press(g::action::third_person);
  require(third.render_camera().external, "F7 toggled the view off instead of selecting it");
  for(unsigned int i{0}; i < 240; ++i) {
    g::input_state input{
      .throttle_up{i < 20},
      .weapons{.gun{i % 4 == 0}}
    };
    if(i > 120) input.stick.roll = 200;
    first.advance_time(input, 1.0 / 60);
    third.advance_time(input, 1.0 / 60);
    static_cast<void>(third.render_camera());
    if(i % 19 == 0) {
      third.press(g::action::first_person);
      third.press(g::action::third_person);
    }
  }
  equivalent(first, third);
  first.press(g::action::eject);
  third.press(g::action::eject);
  require(third.render_camera().subject && third.render_camera().subject->type == w::object_type::ground_crew, "ejection did not switch the chase subject to the pilot");
  for(unsigned int i{0}; i < 120; ++i) {
    g::input_state const input{
      .walk_forward{true},
      .look_yaw{20},
      .weapons{.gun{i % 9 == 0}}
    };
    first.advance_time(input, 1.0 / 60);
    third.advance_time(input, 1.0 / 60);
    static_cast<void>(third.render_camera());
  }
  equivalent(first, third);
  third.press(g::action::toggle_remote);
  require(third.render_camera().subject->type == w::object_type::ground_crew, "remote controls moved the chase view away from the person");
  third.press(g::action::toggle_map);
  require(third.render_camera().map_mode && !third.render_camera().subject, "chase view replaced the map");
  third.press(g::action::toggle_map);
  require(third.render_camera().external, "closing the map forgot the chase view");
  third.press(g::action::first_person);
  require(!third.render_camera().external && !third.render_camera().subject && !third.render_camera().cockpit, "F6 did not restore first person on foot");
  g::session cockpit{geometry, theatre, true};
  cockpit.press(g::action::toggle_cockpit);
  cockpit.press(g::action::third_person);
  cockpit.press(g::action::first_person);
  require(cockpit.render_camera().cockpit && !cockpit.render_camera().external, "F6 did not restore the normal cockpit after L/F7");
  cockpit.begin_builder();
  cockpit.press(g::action::third_person);
  require(!cockpit.render_camera().external && !cockpit.render_camera().subject, "F7 interfered with the mission builder");
}

void attitude_checks(r::geometry_bank const &geometry) {
  // At altitude the aircraft should stay in the same place and orientation on
  // screen through banks and loops: rotate the entire camera rig with it.
  for(auto const &pose : std::array<m::angles, 8>{{
    {0, 0, 0}, {8192, 5000, 8192}, {30000, 16000, 16384}, {30000, 16384, 32768},
    {40000, 20000, 49152}, {50000, 32768, 40000}, {10000, 60000, 65535}, {0, 0, 32768},
  }}) {
    w::theatre theatre;
    theatre.start.z = 720;
    theatre.objects.push_back({
      .position{0, -3000, 720},
      .attitude{pose},
      .type{w::object_type::aircraft},
      .flags{1}
    });
    g::session game{geometry, theatre};
    game.advance({});
    require(game.player() == g::player_mode::in_aircraft, "attitude fixture failed to board");
    game.relocate({
      .title{"Chase attitude check"},
      .position{0, 0, 200000},
      .heading{pose.heading}
    });
    game.press(g::action::third_person);
    auto const view{game.render_camera()};
    auto const body{m::rotation_real(m::real_angles(game.craft().attitude))};
    auto const local_eye{body.inverse(vec3<double>{view.position} - vec3<double>{game.craft().position})};
    require((local_eye - vec3<double>{-11000, 0, 2600}).length() < 8,
      "chase position did not rotate with the aircraft's full attitude");
    auto const camera{m::rotation_real(m::real_angles(view.attitude))};
    auto const right{camera.inverse(body.apply({0, -700, 0}))};
    auto const left{camera.inverse(body.apply({0, 700, 0}))};
    require(std::abs(left.z - right.z) < 2 && left.y > right.y,
      "camera bank did not keep the aircraft's wings level in the chase view");
    auto const forward{camera.inverse(body.apply({1000, 0, 0}))};
    require(forward.x > 970 && forward.z > 190 && forward.z < 210 && std::abs(forward.y) < 2,
      "chase aim changed relative to the aircraft during a turn or loop");
    game.press(g::action::eject);
    require(game.render_camera().attitude.roll == 0, "on-foot camera inherited the aircraft's bank");
  }
}

void aim_checks(r::geometry_bank const &geometry) {
  /// The chase view's sight marks where the aircraft's machine guns' rounds go, not a point near along their line, which
  /// the camera above it sees below the rest: where a round fired now expires, in level flight, or where it meets the
  /// ground, in a dive; the pistol's stays the short way ahead that it was
  auto const theatre{w::load_theatre("morning")};
  for(bool const diving : {false, true}) {
    g::session game{geometry, theatre};
    // Whichever way the nose pitches down, 20 degrees of it.
    for(m::angle const pitch : {m::angle{3641}, static_cast<m::angle>(-3641)}) {
      game.begin_scripted_flight({0, 0, 100'000}, {.heading{8000}, .pitch{diving ? pitch : m::angle{0}}}, 6000, 100, false, 7);
      if(!diving || m::transform(game.craft().body_to_world, {1000, 0, 0}).z < -300) break;
    }
    game.press(g::action::third_person);
    game.advance({});
    // The guns fire every few steps: the aim is taken just before the step that fires.
    auto const &objects{game.world().objects};
    auto const fired{[](auto const &object){return object.type == w::object_type::bullets && object.flags != 0;}};
    auto view{game.render_camera()};
    auto start{vec3<double>{game.craft().position}};
    for(unsigned int n{0}; n != 20 && std::ranges::none_of(objects, fired); ++n) {
      view = game.render_camera();
      start = vec3<double>{game.craft().position};
      game.advance({.weapons{.gun{true}}});
    }
    auto const round{std::ranges::find_if(objects, fired)};
    require(round != objects.end(), "the guns fired no round");
    require(view.external && view.aim_point, "the chase view of an aircraft flown has no aim");
    auto const aim{vec3<double>{*view.aim_point}};
    double const range{(aim - start).length()};
    // A round flies some kilometres: far enough that the camera, 26 m above its line, sees its end where it is aimed.
    require(range > 200'000 && range < 600'000, "the aim is not along the rounds' flight");
    require(diving == (view.aim_point->z == 0), "the aim is not on the ground in a dive, or is in level flight");
    auto last{vec3<double>{round->position}};
    unsigned int steps{0};
    for(; steps != 200 && round->flags != 0 && round->type == w::object_type::bullets; ++steps) {
      last = vec3<double>{round->position};
      game.advance({});
    }
    double const miss{(last - aim).length()};
    std::cout << std::format("A round fired {} flew {} steps and ended {:.0f} m from the aim {:.0f} m away\n", diving ? "in a dive" : "level", steps, miss / 100, range / 100);
    require(steps > 10 && steps < 200, "the round did not fly, or never ended");
    // Rounds wander a little as they fly, and leave the wings 7 m either side of the nose.
    require(miss < range * 0.05, "a round ended away from where the chase view's sight marked");
    require(diving == (last.z == 0), "the round did not end as the aim foresaw: on the ground in a dive, in the air in level flight");
  }
  // On foot the pistol's sight stays 300 m along the pilot's own line.
  g::session walker{geometry, theatre};
  walker.press(g::action::third_person);
  walker.advance({});
  auto const view{walker.render_camera()};
  require(walker.player() == g::player_mode::on_foot && view.aim_point, "the on-foot chase view has no aim");
  require(std::abs((vec3<double>{*view.aim_point} - vec3<double>{walker.pilot().position}).length() - 30'000) < 30, "the pistol's aim moved");
}

void boarding_checks(r::geometry_bank const &geometry) {
  for(uint16_t const variant : {uint16_t{0}, uint16_t{0x1000}, uint16_t{0x2000}}) {
    w::theatre theatre;
    theatre.start.z = 720;
    theatre.objects.push_back({
      .position{0, -3000, 720},
      .attitude{},
      .type{w::object_type::aircraft},
      .flags{static_cast<uint16_t>(1u | variant)}
    });
    g::session game{geometry, theatre};
    game.press(g::action::third_person);
    game.advance({});
    require(game.player() == g::player_mode::in_aircraft, "chase camera prevented boarding a nearby aircraft");
    require(game.render_camera().subject && (game.render_camera().subject->flags & 0x3000u) == variant,
      "external aircraft lost its standard, reserve or experimental variant");
    game.press(g::action::eject);
    require(game.render_camera().subject->type == w::object_type::ground_crew, "grounded exit did not retain third person");
    game.advance_time({.walk_backward{true}}, 2);
    game.advance_time({.walk_forward{true}}, 3);
    require(game.player() == g::player_mode::in_aircraft && game.render_camera().external
      && game.render_camera().subject->type == w::object_type::aircraft, "walking back into the aircraft failed or forgot third person");
  }
}

void surface_checks(r::geometry_bank const &geometry) {
  /// The drawn view carries the stick, pedals and flaps of the aircraft flown, for its control surfaces, and of none other
  w::theatre theatre;
  theatre.start.z = 720;
  theatre.objects.push_back({
    .position{0, -3000, 720},
    .attitude{},
    .type{w::object_type::aircraft},
    .flags{1}
  });
  g::session game{geometry, theatre};
  require(!game.render_camera().surfaces, "a pilot with no aircraft has control surfaces");
  game.advance({});
  require(game.player() == g::player_mode::in_aircraft, "the nearby aircraft was not boarded");
  auto at{[&](r::model_control const control){return game.render_camera().surfaces.value().controls[std::to_underlying(control)];}};
  using enum r::model_control;
  require(game.render_camera().surfaces && game.render_camera().surfaces->object == 0 && at(aileron) == 0 && at(elevator) == 0 && at(rudder) == 0 && at(flaps) == 0,
    "the boarded aircraft's controls are not at rest");
  // What turned the pilot, in the frame they climb aboard, doesn't move them either.
  // One that updates, as the theatres' do, is boarded earlier in the step than one that doesn't. Nor does the stick draw
  // the message about steering on the ground, which is given only once.
  for(uint16_t const flags : {uint16_t{1}, uint16_t{0x11}, uint16_t{0x1f1}}) {
    for(double const seconds : {1.0 / 60, 0.2}) {
      theatre.objects.back().flags = flags;
      g::session boarded{geometry, theatre};
      boarded.take_radio();
      boarded.advance_time({.stick{.roll{512}, .pitch{-256}}, .accelerated_walking{true}}, seconds);
      require(boarded.player() == g::player_mode::in_aircraft && boarded.render_camera().surfaces, "the aircraft was not boarded within a frame");
      require(std::ranges::all_of(boarded.render_camera().surfaces->controls, [](auto const by){return by == 0;}), "the stick that turned the pilot flew the aircraft they boarded");
      require(boarded.take_radio() != r::radio_notice::ground_steering, "the stick that turned the pilot drew the message about steering on the ground");
    }
  }
  theatre.objects.back().flags = 1;
  // Only a drawn view carries them, as it does the wake.
  require(!game.camera().surfaces, "the simulation's own camera carries the control surfaces");
  g::input_state const held{.stick{.roll{512}, .pitch{-256}, .rudder{-512}}};
  game.advance_time(held, 1.0 / 60);
  game.press(g::action::toggle_flaps);
  require(at(aileron) == 1 && at(elevator) == -0.5 && at(rudder) == -1 && at(flaps) == 1, "the stick, pedals and flaps did not reach the control surfaces");
  game.press(g::action::third_person);
  require(game.render_camera().external && at(aileron) == 1 && at(flaps) == 1, "the chase view lost the control surfaces");
  // Looking around takes the keyboard's stick from the aircraft, and so from its surfaces; the pedals stay.
  auto looking{held};
  looking.view.modifier = true;
  game.advance_time(looking, 1.0 / 60);
  require(at(aileron) == 0 && at(elevator) == 0 && at(rudder) == -1, "the surfaces showed a stick the aircraft did not take");
  // Left on the ground, the aircraft keeps its flaps as they were, and takes no stick.
  game.press(g::action::eject);
  game.advance_time(held, 1.0 / 60);
  require(game.player() == g::player_mode::on_foot && game.render_camera().surfaces && at(aileron) == 0 && at(elevator) == 0 && at(rudder) == 0 && at(flaps) == 1,
    "the aircraft left parked did not keep its flaps down and its other controls at rest");
}

void surface_drawing_checks(r::geometry_bank &geometry) {
  /// The renderer turns the hinged parts of the model drawn for the player's aircraft, and of no other, by its controls
  // A world's own model of the aircraft, which the CPU renderer draws too: a red plate, and a yellow one hinged along
  // its front edge that lies flat at rest and stands upright with the stick pulled right back.
  auto const original{geometry.definition(w::object_type::aircraft).models.near};
  auto const plates{r::parse_replacement_model(std::format(
    "model 1\ntype 2\ntype 28\nreplaces {}\n"
    "polygon 12  200 -100 0  200 100 0  0 100 0  0 -100 0\n"
    "hinge elevator 90  0 0 0  0 100 0\n"
    "polygon 14  -600 -300 0  -600 300 0  0 300 0  0 -300 0\n"
    "end\n", original))};
  w::theatre theatre;
  theatre.start.z = 720;
  theatre.objects.push_back({
    .position{0, -3000, 720},
    .attitude{},
    .type{w::object_type::aircraft},
    .flags{1}
  });
  theatre.models = std::make_shared<r::replacement_bank const>(std::vector{plates});
  g::session game{geometry, theatre};
  game.press(g::action::third_person);
  game.advance({});
  auto view{game.render_camera()};
  require(game.player() == g::player_mode::in_aircraft && view.subject && view.subject->type == w::object_type::aircraft && view.surfaces,
    "the chase view does not show the boarded aircraft with its controls");
  view.gunsight = false;
  auto const cockpit{r::decode_cockpit_mask(r::cockpit_asset())};
  gr::scene_renderer renderer{geometry, cockpit};
  renderer.configure({
    .resolution{800, 600},
    .ground_points{0}
  });
  corncob::render::framebuffer output;
  m::random_source random;
  // How much of the frame the yellow plate covers, drawn in this world at a time on the game's clock, with the
  // elevator's control held this far, or with no controls at all.
  auto yellow{[&](w::theatre const &world, gr::camera eye, double const seconds, std::optional<double> const elevator){
    eye.elapsed = seconds;
    if(elevator) {
      eye.surfaces->controls = {};
      eye.surfaces->controls[std::to_underlying(r::model_control::elevator)] = *elevator;
    } else {
      eye.surfaces.reset();
    }
    renderer.render(world, eye, 0, 0, random, output);
    return std::ranges::count(renderer.indexed_frame().pixels, uint8_t{14});
  }};
  auto const &world{game.world()};
  auto const rest{yellow(world, view, 100, 0)};
  auto const pulled{yellow(world, view, 200, 1)};
  require(rest > 50 && pulled > rest * 2, "a pull on the stick did not stand the hinged plate up");
  // A twentieth of a second after the stick is let go, the plate is still most of the way up: it follows at its rate.
  auto const falling{yellow(world, view, 200.05, 0)};
  require(falling > rest + (pulled - rest) / 4 && falling < pulled, "the hinged plate jumped to its control instead of following it");
  // A frame with no controls, as the map's are, draws it at rest and leaves it where it was for the next.
  require(yellow(world, view, 200.06, std::nullopt) == rest, "a frame with no controls drew the hinged plate turned");
  auto const later{yellow(world, view, 200.07, 0)};
  require(later > rest && later < falling, "a frame with no controls made the hinged plate forget where it was");
  require(yellow(world, view, 300, 0) == rest, "the hinged plate did not come back to rest");
  // Flown by remote control or left parked, the aircraft is one of the theatre's objects: its plate turns, and that of
  // no other object.
  auto parked{world};
  parked.objects.front() = *view.subject;
  parked.objects.push_back(*view.subject);
  parked.objects.back().position.y += 4000;
  auto outside{view};
  outside.subject.reset();
  outside.surfaces->object = 0;
  auto const both_rest{yellow(parked, outside, 400, 0)};
  auto const one_pulled{yellow(parked, outside, 500, 1)};
  outside.surfaces->object = 7;
  require(both_rest > rest && one_pulled > both_rest + (pulled - rest) / 2 && one_pulled < both_rest + (pulled - rest) * 3 / 2,
    "the controls did not turn the plate of the player's aircraft alone among the theatre's");
  require(yellow(parked, outside, 600, 1) == both_rest, "the controls turned the plate of an aircraft that is not the player's");
}

void parked_checks(r::geometry_bank const &geometry) {
  // A parked aircraft where the chase camera would sit draws the camera back towards the subject, outside its model.
  w::theatre theatre;
  theatre.start.z = 720;
  theatre.objects.push_back({
    .position{0, -3000, 720},
    .attitude{},
    .type{w::object_type::aircraft},
    .flags{1}
  });
  g::session open{geometry, theatre};
  open.advance({});
  open.press(g::action::third_person);
  auto const clear{open.render_camera().position};
  auto parked{theatre.objects.front()};
  parked.position = clear;
  parked.position.z -= 300;
  theatre.objects.push_back(parked);
  g::session crowded{geometry, theatre};
  crowded.advance({});
  crowded.press(g::action::third_person);
  require(crowded.player() == g::player_mode::in_aircraft && crowded.craft().position == open.craft().position, "the parked aircraft changed which aircraft was boarded");
  auto const world_before{w::encode_theatre(crowded.world())};
  auto const view{crowded.render_camera()};
  require(crowded.camera().position == open.camera().position, "keeping the camera clear moved the logical observer");
  auto const &box{geometry.bounds(geometry.definition(w::object_type::aircraft).models.near)};
  require(!in_box(box, model_local(geometry, parked, view.position)), "the chase camera sat inside a parked aircraft");
  auto const subject{vec3<double>{crowded.craft().position}};
  auto const pulled{vec3<double>{view.position} - subject};
  auto const wanted{vec3<double>{clear} - subject};
  require(pulled.length() < wanted.length() - 100 && (pulled / pulled.length() - wanted / wanted.length()).length() < 0.001,
    "the chase camera did not move straight towards its subject");
  require(w::encode_theatre(crowded.world()) == world_before, "keeping the camera clear changed the world");
  // A turned model is measured in its own axes: place a banked, pitched aircraft's middle on the chase point the
  // way the renderer turns its vertices, then require the camera outside it in those axes.
  for(auto const pose : {m::angles{8192, 5000, 8192}, m::angles{30000, 16000, 16384}}) {
    auto const inverse{m::make_inverse_rotation(pose)};
    vec3<double> const middle{(vec3<double>{box.low} + vec3<double>{box.high}) * 0.5};
    auto const placed{m::real_rotation{{vec3<double>{inverse.rows[0]}, vec3<double>{inverse.rows[1]}, vec3<double>{inverse.rows[2]}}}.apply(middle) * 2 / 32768.0};
    auto turned{theatre.objects.front()};
    turned.attitude = pose;
    turned.position = {static_cast<int32_t>(std::lround(clear.x - placed.x)), static_cast<int32_t>(std::lround(clear.y - placed.y)), static_cast<int32_t>(std::lround(clear.z - placed.z))};
    w::theatre banked{theatre};
    banked.objects.resize(1);
    banked.objects.push_back(turned);
    g::session swerved{geometry, banked};
    swerved.advance({});
    swerved.press(g::action::third_person);
    auto const kept{swerved.render_camera().position};
    require(swerved.craft().position == open.craft().position && kept != clear && !in_box(box, model_local(geometry, turned, kept)), "the chase camera sat inside a turned aircraft");
  }
  // A model the subject stands just outside of, closer than the clearance, still keeps the camera out of the model itself.
  auto const &orb_box{geometry.bounds(geometry.definition(w::object_type::generator_orb).models.near)};
  auto orb{theatre.objects.front()};
  orb.type = w::object_type::generator_orb;
  orb.position = {theatre.objects.front().position.x - 2 * (orb_box.high.x + 50), theatre.objects.front().position.y, clear.z};
  auto const in_orb{[&](m::world_position const &position){return in_box(orb_box, model_local(geometry, orb, position));}};
  require(!in_orb(open.craft().position) && in_orb(clear), "the generator orb no longer sits where the camera would be");
  theatre.objects.resize(1);
  theatre.objects.push_back(orb);
  g::session beside{geometry, theatre};
  beside.advance({});
  beside.press(g::action::third_person);
  require(beside.craft().position == open.craft().position && !in_orb(beside.render_camera().position), "the chase camera sat inside a model beside its subject");
  // A crash-landed aircraft is drawn as a taller wreck, and the camera keeps out of the wreck as drawn.
  auto wreck{theatre.objects.front()};
  wreck.position = {clear.x, clear.y, theatre.objects.front().position.z};
  wreck.flags |= 0x100u;
  auto const &wreck_box{geometry.bounds(geometry.appearance(wreck).near)};
  require(in_box(wreck_box, model_local(geometry, wreck, clear)) && !in_box(box, model_local(geometry, wreck, clear), 100), "the wreck no longer rises above the intact aircraft's box at the camera");
  theatre.objects.resize(1);
  theatre.objects.push_back(wreck);
  g::session wrecked{geometry, theatre};
  wrecked.advance({});
  wrecked.press(g::action::third_person);
  require(wrecked.craft().position == open.craft().position && !in_box(wreck_box, model_local(geometry, wreck, wrecked.render_camera().position)),
    "the chase camera sat inside a wrecked aircraft");
  // A long chain of overlapping models along the camera's line, such as a crowd of ground crew, is passed through whole.
  auto const &crew_box{geometry.bounds(geometry.definition(w::object_type::ground_crew).models.near)};
  auto const subject_position{vec3<double>{open.craft().position}};
  auto const line{vec3<double>{clear} - subject_position};
  // Each model covers a stretch of the line either side of its centre, and a longer one with its clearance. Spaced
  // a little more than the longer stretch, each place the camera stops short of one model is inside the next.
  auto stretch{[&](double const margin){
    double result{1};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      if(line[axis] != 0) result = std::min(result, ((crew_box.high[axis] - crew_box.low[axis]) * 0.5 + margin) / std::abs(line[axis] * 0.5));
    }
    return result;
  }};
  double const reach{stretch(100)};
  double const step{reach + stretch(0) / 2};
  unsigned int constexpr crowd{12};
  require(1 - crowd * step - reach > 0.05, "the ground crew no longer fit between the camera and its subject");
  theatre.objects.resize(1);
  std::vector<w::placed_object> crew;
  for(unsigned int k{0}; k != crowd; ++k) {
    auto const centre{subject_position + line * (1 - k * step) - (vec3<double>{crew_box.low} + vec3<double>{crew_box.high})};
    crew.push_back({
      .position{static_cast<int32_t>(std::lround(centre.x)), static_cast<int32_t>(std::lround(centre.y)), static_cast<int32_t>(std::lround(centre.z))},
      .attitude{},
      .type{w::object_type::ground_crew},
      .flags{1}
    });
    theatre.objects.push_back(crew.back());
  }
  g::session crowded_line{geometry, theatre};
  crowded_line.advance({});
  crowded_line.press(g::action::third_person);
  auto const through{crowded_line.render_camera().position};
  require(crowded_line.craft().position == open.craft().position && std::ranges::none_of(crew, [&](w::placed_object const &member){
    return in_box(crew_box, model_local(geometry, member, through));
  }), "the chase camera stopped inside a chain of models");
  // The GPU's replacement control tower is taller than the original: the camera keeps out of it only while it is drawn.
  auto const tower_model{geometry.definition(w::object_type::control_tower).models.near};
  auto const *const replacement{r::embedded_replacements().find(w::object_type::control_tower, tower_model)};
  require(replacement != nullptr, "the control tower has no replacement model");
  auto const &original_tower{geometry.bounds(tower_model)};
  double const height{(original_tower.high.z + 100 + replacement->bounds.high.z) / 2.0};
  require(height < replacement->bounds.high.z, "the replacement tower is no taller than the original");
  auto tower{theatre.objects.front()};
  tower.type = w::object_type::control_tower;
  tower.position = {clear.x, clear.y, clear.z - static_cast<int32_t>(std::lround(2 * height))};
  theatre.objects.resize(1);
  theatre.objects.push_back(tower);
  g::session towered{geometry, theatre};
  towered.advance({});
  towered.press(g::action::third_person);
  require(towered.craft().position == open.craft().position && towered.render_camera().position == clear, "the original tower moved a camera above it");
  require(!in_box(replacement->bounds, model_local(geometry, tower, towered.render_camera(true).position)), "the chase camera sat inside the replacement tower");
  // The rescue van is marked temporary but is a solid vehicle; a shard is a passing effect and is not avoided.
  // Vehicles move in a step, so these are checked before the first one, from where the camera is then.
  theatre.objects.resize(1);
  g::session unstepped{geometry, theatre};
  unstepped.press(g::action::third_person);
  auto const start_clear{unstepped.render_camera().position};
  require(start_clear != unstepped.craft().position, "the chase camera did not leave its subject before the first step");
  auto centred{[&](w::object_type const type){
    auto object{theatre.objects.front()};
    object.type = type;
    object.flags = 1;
    auto const &box{geometry.bounds(geometry.appearance(object).near)};
    for(unsigned int axis{0}; axis != 3; ++axis) object.position[axis] = start_clear[axis] - (box.low[axis] + box.high[axis]);
    return object;
  }};
  theatre.objects.push_back(centred(w::object_type::rescue_van));
  g::session rescued{geometry, theatre};
  rescued.press(g::action::third_person);
  auto const &van{rescued.world().objects[1]};
  auto const &van_box{geometry.bounds(geometry.appearance(van).near)};
  require(van.type == w::object_type::rescue_van && in_box(van_box, model_local(geometry, van, start_clear)), "the rescue van does not hold the chase point");
  require(rescued.craft().position == unstepped.craft().position && !in_box(van_box, model_local(geometry, van, rescued.render_camera().position)), "the chase camera sat inside a rescue van");
  theatre.objects.resize(1);
  theatre.objects.push_back(centred(w::object_type::shard_2));   // The other shard is flat and holds nothing.
  g::session burning{geometry, theatre};
  burning.press(g::action::third_person);
  auto const &burnt{burning.world().objects[1]};
  require(burnt.type == w::object_type::shard_2 && in_box(geometry.bounds(geometry.appearance(burnt).near), model_local(geometry, burnt, start_clear)), "the shard does not hold the chase point");
  require(burning.render_camera().position == start_clear, "a passing shard moved the chase camera");
  // A disc of odd diameter is drawn with half that as its radius, so its box reaches the next whole unit.
  r::disc_cloud const odd{.discs{{.position{0, 0, 0}, .diameter{3}, .colour{}}}};
  std::array<r::primitive, 1> const odd_shapes{odd};
  auto const odd_bounds{r::shape_bounds(odd_shapes)};
  require(odd_bounds.low.x == -2 && odd_bounds.high.x == 2 && odd_bounds.high.z == 2, "an odd disc's box fell short of its drawn radius");

  // On foot, a model behind the pilot draws the camera back without taking it below its height above the ground.
  w::theatre field;
  g::session walker{geometry, field};
  walker.press(g::action::third_person);
  auto const pilot{walker.camera().position};
  auto const behind{walker.render_camera().position};
  orb.position = {pilot.x + (behind.x < pilot.x ? -1 : 1) * 2 * (orb_box.high.x + 50), behind.y, behind.z};
  require(pilot.z < 200 && !in_orb(pilot) && in_orb(behind), "the generator orb no longer sits behind the pilot");
  field.objects.push_back(orb);
  g::session hemmed{geometry, field};
  hemmed.press(g::action::third_person);
  auto const kept{hemmed.render_camera().position};
  require(hemmed.camera().position == pilot && !in_orb(kept) && kept.z >= 200, "the on-foot chase camera went inside a model or below its floor");
}

void rendering_checks(r::geometry_bank &geometry) {
  auto const cockpit{r::decode_cockpit_mask(r::cockpit_asset())};
  gr::scene_renderer renderer{geometry, cockpit};
  renderer.configure({
    .resolution{800, 600},
    .ground_points{0}
  });
  corncob::render::framebuffer output;
  m::random_source random;
  w::theatre theatre;
  theatre.start = {0, 0, 720};
  g::session pedestrian{geometry, theatre};
  pedestrian.press(g::action::third_person);
  auto view{pedestrian.render_camera()};
  view.gunsight = false;
  auto const stats{renderer.render(pedestrian.world(), view, 0, 0, random, output)};
  require(stats.objects == 1, "third-person pilot was not rendered");
  auto const &frame{renderer.indexed_frame()};
  auto const red{std::ranges::count(frame.pixels, uint8_t{12})};
  require(red > 500, "player shirt was not red or the pilot was off screen");
  auto const player_frame{frame.pixels};
  view.subject.reset();
  view.external = false;
  theatre.objects.push_back(*pedestrian.render_camera().subject);
  renderer.render(theatre, view, 0, 0, random, output);
  require(std::ranges::count(frame.pixels, uint8_t{12}) == 0 && std::ranges::count(frame.pixels, uint8_t{6}) > 500,
    "player styling leaked into ordinary ground crew");
  require(player_frame != frame.pixels, "player styling was not distinct from ground crew");
  // Pure overhead / ground-looking poses must remain finite and above ground.
  pedestrian.advance_time({.look_pitch{16000}}, 1.0 / 60);
  require(pedestrian.render_camera().position.z >= 200, "looking down put the chase camera underground");
  pedestrian.advance_time({.look_pitch{-32000}}, 1.0 / 60);
  require(pedestrian.render_camera().position.z >= 200, "looking up put the chase camera underground");
  renderer.render(pedestrian.world(), pedestrian.render_camera(), 0, 0, random, output);
  // A wall must occlude the visual-only subject through the same depth buffer.
  auto hidden{pedestrian.render_camera()};
  hidden.position = {-10000, 0, 1000};
  hidden.attitude = {};
  hidden.subject->position = {0, 0, 0};
  hidden.subject->attitude = {};
  theatre.objects.clear();
  theatre.objects.push_back({
    .position{-5000, 0, 16000},
    .attitude{},
    .type{w::object_type::control_tower},
    .flags{1}
  });
  renderer.render(theatre, hidden, 0, 0, random, output);
  require(std::ranges::count(frame.pixels, uint8_t{12}) == 0, "player model drew through a foreground tower");
}
}

int main() {
  r::geometry_bank geometry{r::engine_data_asset()};
  simulation_checks(geometry);
  attitude_checks(geometry);
  aim_checks(geometry);
  boarding_checks(geometry);
  surface_checks(geometry);
  surface_drawing_checks(geometry);
  parked_checks(geometry);
  rendering_checks(geometry);
  auto const bindings{g::default_bindings()};
  for(auto const &[id, key] : {std::pair{g::control_id::first_person, 295}, {g::control_id::third_person, 296}}) {
    auto const found{std::ranges::find(bindings, id, &g::control_binding::id)};
    require(found != bindings.end() && found->key == key && found->context == g::control_context::both, "F6/F7 defaults do not work in both contexts");
  }
  require(std::ranges::none_of(bindings, [](auto const &b){return b.matches_key(297);}), "F8 was not left free");
  std::cout << "Third-person cameras, player visuals, control surfaces, isolation and bindings passed\n";
}
