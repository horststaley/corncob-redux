#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/campaign.h"
#include "game/front_end.h"
#include "game/key_input.h"
#include "game/session.h"
#include "game/split_screen.h"
#include "game/two_players.h"
#include "graphics/world_backend.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace world = corncob::world;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}
bool same(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

void check_sharing() {
  /// One controller is the second player's, who has no keyboard; of two or more, the first two are one each
  std::array<int, 3> constexpr devices{2, 5, 7};
  using shared = std::array<std::optional<int>, 2>;
  require(game::share_pads({}) == shared{}, "a controller was found where none is connected");
  require(game::share_pads(std::span{devices}.first(1)) == shared{std::nullopt, 2}, "the only controller is not the second player's");
  require(game::share_pads(devices) == shared{2, 5}, "two controllers are not one each");
}

void check_pads(corncob::resources::geometry_bank const &geometry) {
  /// Each controller acts for its own player: a held button once, the stick beside the keyboard's, and Start for both
  game::session session{geometry, world::load_theatre(game::two_player_world)};
  game::begin_two_players(session);
  auto of{[&](unsigned int const player, auto const &read){
    session.select(player);
    auto result{read(session)};
    session.select(0);
    return result;
  }};
  auto flaps{[](game::session const &game){return game.craft().flaps;}};
  auto view{[](game::session const &game){return std::array{game.chasing(), game.rear_mirror(), game.cockpit_shown()};}};
  std::array<game::pad_history, 2> history{};
  auto hold{[&](unsigned int const player, game::pad_sample const &pad, game::input_state const &keyboard = {}){
    std::array<std::optional<game::pad_sample>, 2> pads{};
    pads[player] = pad;
    std::array<game::input_state, 2> inputs{keyboard, game::input_state{}};
    game::fly_with_pads(session, pads, history, inputs);
    return inputs;
  }};
  bool const first_flaps{of(0, flaps)};
  bool const second_flaps{of(1, flaps)};
  hold(1, {.y{true}});
  hold(1, {.y{true}});
  require(of(1, flaps) != second_flaps && of(0, flaps) == first_flaps, "a held flaps button did not move its own player's flaps once");
  hold(1, {});

  auto const flown{hold(1, {.stick{32'767, -32'767}, .a{true}, .left_bumper{true}, .left_trigger{true}, .right_trigger{true}})};
  auto const &second{flown[1]};
  require(second.stick.roll > 0 && second.stick.pitch < 0 && second.stick.rudder > 0 && second.throttle_up && second.weapons.gun && second.weapons.missile, "a controller does not fly");
  require(flown[0].stick.roll == 0 && !flown[0].weapons.gun && !flown[0].throttle_up, "one player's controller flew the other's aircraft");
  auto const both{hold(0, {.stick{32'767, 0}, .right_trigger{true}}, {.stick{.roll{-512}}, .throttle_up{true}})};
  require(both[0].stick.roll == -512 && both[0].weapons.gun && both[0].throttle_up, "the first player's keyboard and controller do not act together");

  for(auto const &expected : {std::array{true, false, false}, std::array{true, true, false}, std::array{false, true, true}, std::array{false, false, false}}) {
    hold(1, {.back{true}});
    hold(1, {});
    require(of(1, view) == expected && of(0, view) == std::array{false, false, false}, "Back does not go round its own player's views");
  }
  hold(1, {.start{true}});
  require(session.is_paused() && of(0, [](game::session const &game){return game.is_paused();}), "Start did not pause both players");
  hold(1, {});
  hold(0, {.start{true}});
  require(!session.is_paused(), "the other player's Start did not go on");
  hold(0, {});
  for(bool const pausing : {true, false}) {
    // hold() lets go of the other's controller, so both are given here
    std::array<std::optional<game::pad_sample>, 2> const pads{game::pad_sample{.start{true}}, game::pad_sample{.start{true}}};
    std::array<game::input_state, 2> inputs{};
    game::fly_with_pads(session, pads, history, inputs);
    require(session.is_paused() == pausing, "both players' Start at once did not count once");
    history = {};
  }

  // a button held while the controllers change hands, or as a game starts, is nobody's until let go
  history = {};
  auto const flaps_before{std::array{of(0, flaps), of(1, flaps)}};
  hold(0, {.device{3}, .y{true}});
  require(of(0, flaps) == flaps_before[0], "a button held as the game started moved the flaps");
  hold(1, {.device{3}, .y{true}});
  require(of(1, flaps) == flaps_before[1], "a button held on a controller that became the other player's moved their flaps");
  hold(1, {.device{3}});
  hold(1, {.device{3}, .y{true}});
  require(of(1, flaps) != flaps_before[1], "a controller that changed hands no longer moves the flaps");
  // nor does the stick fly, or anything else held act; each counts again once it has been let go, whatever is held still
  auto idle{[](game::input_state const &input){
    return input.stick.roll == 0 && input.stick.pitch == 0 && input.stick.rudder == 0 && !input.stick.brakes && !input.throttle_up && !input.throttle_down
      && !input.weapons.gun && !input.weapons.missile && !input.view.modifier;
  }};
  for(int const device : {4, 5}) {
    game::pad_sample const all{.device{device}, .stick{20'000, -32'767}, .a{true}, .b{true}, .left_bumper{true}, .left_trigger{true}, .right_trigger{true}, .left_stick{true}, .up{true}};
    require(idle(hold(1, all)[1]) && idle(hold(1, all)[1]), "what is held on a controller that became the other player's flies their aircraft");
    auto turned{all};
    turned.stick = {-20'000, 0};
    require(idle(hold(1, turned)[1]), "a stick held since before a controller changed hands flies once it is moved");
    hold(1, {.device{device}, .stick{3000, -3000}, .right_trigger{true}});
    auto const again{hold(1, all)[1]};
    require(again.stick.roll > 0 && again.stick.pitch < 0 && again.stick.rudder > 0 && again.stick.brakes && again.throttle_up && again.throttle_down
      && again.weapons.missile && again.view.modifier && !again.weapons.gun, "what was let go doesn't act again, or what wasn't does");
    hold(1, {.device{device}});
    require(hold(1, all)[1].weapons.gun, "a trigger let go does not fire again");
  }
  history = {};

  auto const looking{hold(0, {.up{true}}, {.view{.left{true}, .below{true}, .modifier{true}}})[0].view};
  require(looking.up && looking.left && looking.below && looking.modifier && !looking.right && !looking.down, "looking with the controller stops looking with the keyboard");
  require(!hold(0, {}, {.view{.below{true}}})[0].view.modifier, "the controller looks around by itself");
  // the arrow keys fly unless they look around, when the stick is the controller's
  auto const keys_look{hold(0, {.stick{32'767, 0}}, {.stick{.roll{-512}}, .view{.left{true}, .modifier{true}}})[0]};
  require(keys_look.stick.roll > 0 && keys_look.joystick_controlled, "looking with the keys takes the stick from the controller");
  auto const keys_fly{hold(0, {.up{true}}, {.stick{.roll{-512}}, .view{.left{true}, .below{true}}})[0]};
  require(keys_fly.stick.roll == -512 && keys_fly.joystick_controlled && keys_fly.view.up && keys_fly.view.below && !keys_fly.view.left, "looking with the controller stops the keys flying");

  hold(1, {.right_stick{true}});
  require(of(1, [](game::session const &game){return game.player();}) == game::player_mode::on_foot && session.player() == game::player_mode::in_aircraft, "a player did not leave their aircraft alone");
  auto const walk{hold(1, {.stick{0, -32'767}, .a{true}})};
  require(walk[1].walk_forward && walk[1].jump && !walk[1].throttle_up, "a controller does not walk");
  hold(1, {});
  auto const afoot{of(1, view)};
  hold(1, {.back{true}});
  hold(1, {});
  require(of(1, view) != afoot && of(1, view)[0], "Back on foot does not go to the view from behind");
  hold(1, {.back{true}});
  hold(1, {});
  require(of(1, view) == afoot, "Back on foot does not come back to the view it left");
  of(1, [](game::session &game){game.press(game::action::toggle_cockpit); return true;});
  hold(1, {.back{true}});
  hold(1, {});
  require(of(1, view)[0], "Back on foot changes only the panel, which isn't seen there");
  of(1, [](game::session &game){game.press(game::action::toggle_remote); return true;});
  require(!of(1, [](game::session const &game){return game.remote_control();}), "one who has left their aircraft in a dogfight flies it by remote control");
}

void check_start(corncob::resources::geometry_bank const &geometry) {
  /// Both begin on the runway in whole aircraft, apart and facing, and can take off past each other
  game::session session{geometry, world::load_theatre(game::two_player_world)};
  game::begin_two_players(session);
  auto place{[&](unsigned int const player){
    session.select(player);
    require(session.player() == game::player_mode::in_aircraft && session.aircraft_damage().total == 0, "a player does not start in a whole aircraft");
    maths::world_position at{session.craft().position};
    session.select(0);
    return at;
  }};
  require(session.two_players() && session.selected_player() == 0, "the game does not start with two players");
  require(place(1).x - place(0).x > 300'000, "the players do not start apart");
  game::input_state input{.throttle_up{true}};
  session.set_second_input(input);
  for(unsigned int step{0}; step != 200; ++step) session.advance(input);
  input = {.stick{.pitch{200}}};
  session.set_second_input(input);
  for(unsigned int step{0}; step != 300; ++step) session.advance(input);
  require(place(0).z > 2000 && place(1).z > 2000, "the players did not both take off");
}

void check_picture(corncob::resources::geometry_bank &geometry, corncob::resources::collection const &assets) {
  /// Each half is its own player's view, with their readings and the other's aircraft in it, and holds still while paused
  auto const cockpit{corncob::resources::decode_cockpit_mask(corncob::resources::cockpit_asset())};
  game::session session{geometry, world::load_theatre(game::two_player_world)};
  game::begin_two_players(session);
  maths::world_position const start{session.world().start.x, session.world().start.y - 6000, corncob::flight::landing_state::aircraft_height};
  session.start_in_aircraft(start, {});
  session.select(1);
  session.start_in_aircraft({start.x + 9000, start.y, start.z}, {.heading{32'768}});
  session.select(0);
  game::split_screen screen{geometry, cockpit, assets.file("font8.bin")};
  corncob::graphics::scene_settings settings;
  settings.resolution = {640, 401};
  settings.ground_points = 0;
  screen.configure(settings);
  auto draw{[&]{
    render::framebuffer picture;
    screen.render(session, {}, false, picture);
    require(picture.width == 640 && picture.height == 400 && picture.pixels.size() == 640 * 400, "the picture is not both halves");
    require(session.selected_player() == 0, "drawing left the other player selected");
    return picture;
  }};
  // The rows of one half that differ between two pictures, below the line of readings.
  auto changed{[](render::framebuffer const &a, render::framebuffer const &b, unsigned int const half){
    unsigned int count{0};
    for(unsigned int y{half * 200 + 16}; y != half * 200 + 198; ++y) {
      for(unsigned int x{0}; x != 640; ++x) count += !same(a.pixels[y * 640 + x], b.pixels[y * 640 + x]);
    }
    return count;
  }};
  draw();
  auto const facing{draw()};
  for(unsigned int const half : {0u, 1u}) {
    auto const from{facing.pixels.begin() + half * 200 * 640};
    require(std::count_if(from, from + 16 * 640, [](auto const &pixel){return same(pixel, corncob::graphics::hud_green);}) > 100, "a half has no readings");
  }
  // Each half's readings are its own player's: only the second's change with the second's throttle.
  auto readings_changed{[&](render::framebuffer const &a, render::framebuffer const &b, unsigned int const half){
    auto const from{static_cast<std::ptrdiff_t>(half * 200 * 640)};
    return !std::equal(a.pixels.begin() + from, a.pixels.begin() + from + 16 * 640, b.pixels.begin() + from, same);
  }};
  session.select(1);
  session.press(game::action::throttle_up);
  session.select(0);
  auto const throttled{draw()};
  require(!readings_changed(facing, throttled, 0) && readings_changed(facing, throttled, 1), "a half does not show its own player's readings");
  require(std::all_of(facing.pixels.begin() + 199 * 640, facing.pixels.begin() + 201 * 640, [](auto const &pixel){return same(pixel, {0, 0, 0});}), "no line divides the halves");
  session.select(1);
  session.start_in_aircraft({start.x - 9000, start.y, start.z}, {.heading{32'768}});
  session.select(0);
  require(changed(facing, draw(), 0) > 100, "the first player does not see the second's aircraft");
  session.select(1);
  session.start_in_aircraft({start.x + 9000, start.y, start.z}, {.heading{32'768}});
  session.select(0);
  session.start_in_aircraft({start.x + 18'000, start.y, start.z}, {});
  require(changed(facing, draw(), 1) > 100, "the second player does not see the first's aircraft");

  auto const live{draw()};
  session.press(game::action::pause);
  auto const paused{draw()};
  require(changed(live, paused, 0) == 0 && changed(live, paused, 1) == 0, "pausing changed the views");
  require(readings_changed(live, paused, 0) && readings_changed(live, paused, 1), "a half does not say that the game is paused");
  require(std::ranges::equal(paused.pixels, draw().pixels, same), "a paused picture moves");

  game::split_screen monochrome{geometry, cockpit, assets.file("font8.bin"), render::video_mode::hercules};
  monochrome.configure(settings);
  render::framebuffer picture;
  monochrome.render(session, {}, false, picture);
  require(std::ranges::all_of(picture.pixels, [](auto const &pixel){return pixel.red == pixel.green && pixel.green == pixel.blue;}), "a monochrome screen shows a colour");
}

class failing_backend final : public corncob::graphics::world_backend {
private:
  unsigned int left;                                                           // How many views it draws, black, before it fails.

  void render(corncob::graphics::world_frame const &, corncob::graphics::view_drawing const &, render::framebuffer &) override {
    if(left-- == 0) throw std::runtime_error{"failed for the test"};
  }

public:
  explicit failing_backend(unsigned int const views) : left{views} {}
};

void check_failure(corncob::resources::geometry_bank &geometry, corncob::resources::collection const &assets) {
  /// The graphics card failing at either half, that very picture has both as the processor draws them
  auto const cockpit{corncob::resources::decode_cockpit_mask(corncob::resources::cockpit_asset())};
  game::session session{geometry, world::load_theatre(game::two_player_world)};
  game::begin_two_players(session);
  session.press(game::action::pause);
  corncob::graphics::scene_settings settings;
  settings.resolution = {640, 400};
  settings.ground_points = 0;
  auto modern{settings};
  modern.renderer = corncob::graphics::renderer_kind::gpu;
  modern.haze = modern.smooth_edges = true;
  game::split_screen plain{geometry, cockpit, assets.file("font8.bin")};
  plain.configure(settings);
  render::framebuffer expected;
  plain.render(session, {}, false, expected);
  for(unsigned int const views : {0u, 1u}) {
    failing_backend backend{views};
    game::split_screen screen{geometry, cockpit, assets.file("font8.bin")};
    screen.configure(modern);
    screen.configure_fallback(settings);
    screen.attach(&backend);
    render::framebuffer picture;
    screen.render(session, {}, false, picture);
    require(!backend.failure().empty() && std::ranges::equal(picture.pixels, expected.pixels, same), "the graphics card's failure left the halves unlike");
  }
}

void check_readings(corncob::resources::geometry_bank &geometry, corncob::resources::collection const &assets) {
  /// A tall, narrow picture's dividing line leaves the readings whole, and one who is out is told of a pause too
  auto const cockpit{corncob::resources::decode_cockpit_mask(corncob::resources::cockpit_asset())};
  game::session session{geometry, world::load_theatre(game::two_player_world)};
  game::begin_two_players(session);
  game::split_screen screen{geometry, cockpit, assets.file("font8.bin")};
  corncob::graphics::scene_settings settings;
  settings.resolution = {640, 4000};
  settings.ground_points = 0;
  screen.configure(settings);
  render::framebuffer picture;
  screen.render(session, {}, false, picture);
  auto lettered{[&](unsigned int const half){
    auto const from{picture.pixels.begin() + half * 2000 * 640};
    return std::count_if(from, from + 16 * 640, [](auto const &pixel){return same(pixel, corncob::graphics::hud_green);});
  }};
  require(lettered(0) > 100 && lettered(1) == lettered(0), "the line between the halves covers the readings");

  auto lettering{[&](render::video_size const size){
    /// All of the readings' pixels in the upper half
    settings.resolution = size;
    screen.configure(settings);
    screen.render(session, {}, false, picture);
    auto const half{static_cast<std::ptrdiff_t>(picture.pixels.size() / 2)};
    return std::count_if(picture.pixels.begin(), picture.pixels.begin() + half, [](auto const &pixel){return same(pixel, corncob::graphics::hud_green);});
  }};
  using rows = std::vector<std::string_view>;
  require(game::reading_rows("  0 MPH      0 FT  THROTTLE   0%  BOMBS 3  DAMAGE 0", 39) == rows{"  0 MPH      0 FT  THROTTLE   0%", "BOMBS 3  DAMAGE 0"}
          && game::reading_rows("  0 MPH      0 FT  THROTTLE   0%  BOMBS 3", 30) == rows{"  0 MPH      0 FT", "THROTTLE   0%  BOMBS 3"}
          && game::reading_rows("PLAY AGAIN", 6) == rows{"PLAY", "AGAIN"} && game::reading_rows("PLAYING", 4) == rows{"PLAY", "ING"},
          "the readings are parted in the wrong places");
  auto const whole{lettering({640, 400})};
  require(lettering({320, 200}) == whole && lettering({160, 100}) == whole, "a narrow picture cuts the readings short");

  session.select(1);
  session.relocate({.title{}, .position{session.world().start.x, session.world().start.y + 200'000, 100}});
  session.select(0);
  session.advance({});
  session.select(1);
  require(session.player() == game::player_mode::dead && game::flight_line(session) == "WINS 0-1  AIRCRAFT LOST", "one who is out is not told so");
  session.press(game::action::pause);
  require(game::flight_line(session) == "WINS 0-1  AIRCRAFT LOST  PAUSED", "one who is out is not told that the game is paused");
  session.press(game::action::pause);
  session.select(0);
  session.press(game::action::eject);
  require(game::flight_line(session) == "WINS 1-0  AIRCRAFT LOST", "one on foot is not told so");
  session.press(game::action::pause);
  require(game::flight_line(session) == "WINS 1-0  AIRCRAFT LOST  PAUSED", "one on foot is not told that the game is paused");
}

void check_other(corncob::resources::geometry_bank const &geometry) {
  /// A player on foot is seen by the other until they die
  game::session session{geometry, world::load_theatre(game::two_player_world)};
  session.start_in_aircraft({session.world().start.x, session.world().start.y, 1000}, {});
  session.add_second_player({session.world().start.x + 20'000, session.world().start.y, 1000}, {});
  auto seen{[&]{
    auto const rival{session.render_camera(false).rival};
    return rival ? std::optional{rival->type} : std::nullopt;
  }};
  auto ended{[&]{
    session.select(1);
    bool const dead{session.player() == game::player_mode::dead};
    session.select(0);
    return dead;
  }};
  session.select(1);
  session.relocate({.title{}, .position{session.world().start.x, session.world().start.y + 200'000, 60'000}});
  session.press(game::action::eject);
  session.select(0);
  require(seen() == world::object_type::ground_crew, "a player on foot is not seen");
  for(unsigned int step{0}; step != 4000 && !ended(); ++step) session.advance({});
  require(ended() && !seen(), "a player who fell to their death still stands there");
}

void check_parachute(corncob::resources::geometry_bank &geometry, corncob::resources::collection const &assets) {
  /// The other player's pilot is drawn as a pilot is, with the parachute they open
  auto const cockpit{corncob::resources::decode_cockpit_mask(corncob::resources::cockpit_asset())};
  game::session session{geometry, world::load_theatre(game::two_player_world)};
  game::begin_two_players(session);
  auto const place{maths::world_position{session.craft().position}};
  session.select(1);
  session.relocate({.title{}, .position{place.x + 3000, place.y, place.z}});
  session.press(game::action::eject);
  session.select(0);
  game::split_screen screen{geometry, cockpit, assets.file("font8.bin")};
  corncob::graphics::scene_settings settings;
  settings.resolution = {640, 400};
  settings.ground_points = 0;
  settings.living_people = true;
  screen.configure(settings);
  std::array<render::framebuffer, 2> pictures;
  for(auto &picture : pictures) {
    session.press(game::action::pause);
    screen.render(session, {}, false, picture);
    session.press(game::action::pause);
    session.select(1);
    session.press(game::action::parachute);
    session.select(0);
  }
  auto const changed{std::ranges::count_if(std::views::iota(16u * 640, 198u * 640), [&](unsigned int const i){return !same(pictures[0].pixels[i], pictures[1].pixels[i]);})};
  require(changed > 50, "a player does not see the other's parachute");
}

void check_menu(corncob::resources::collection const &assets, std::filesystem::path const &scratch, bool const classic) {
  /// More, or the original main menu, has the game only where it is offered, starts it with a controller connected, and has it
  /// back with nothing kept: what flies again is still the mission before it
  using enum game::interface_command;
  std::filesystem::remove_all(scratch);
  {
    game::preferences chosen;
    chosen.classic_menus = classic;
    chosen.save(scratch / "redux.cfg");
  }
  game::campaign_store career{scratch};
  auto const front{std::make_unique<game::front_end>(assets, career, true)};
  auto const page{classic ? game::interface_page::menu : game::interface_page::more};
  if(!classic) front->character('r');
  require(front->current_page() == page, "the page with the game for two did not open");
  render::framebuffer plain;
  front->render(plain);
  front->character('w');
  require(front->current_page() == page && !front->take_launch(), "a game for two started where none is offered");
  front->offer_two_players(false);
  render::framebuffer offered;
  front->render(offered);
  require(!std::ranges::equal(plain.pixels, offered.pixels, same), "the menu does not show the game for two");
  front->character('w');
  require(front->current_page() == game::interface_page::notice && !front->take_launch(), "a game for two started with no controller");
  front->command(accept);
  require(front->current_page() == page, "the notice does not go back to where the game for two was chosen");
  front->offer_two_players(true);
  auto play{[&](bool const pausing){
    front->command(next);                                                      // Nothing is beside it.
    front->command(accept);
    auto const launch{front->take_launch()};
    require(launch && launch->two_players && launch->theatre == game::two_player_world && !launch->training, "the menu did not start a game for two over White Sands");
    front->begin_flight();
    if(pausing) {
      // The options, looked at in a pause, leave the pause menu's own choice behind.
      front->show_menu();
      front->command(down);
      front->command(accept);
      front->command(cancel);
      front->command(cancel);
      require(front->in_flight(), "a pause does not lead back to the game for two");
    }
    front->leave_sortie();
    require(front->take_finish(), "a game for two cannot be left");
    front->finish_two_players();
    require(front->current_page() == page && !front->take_finish() && !front->in_flight(), "leaving a game for two did not return to where it was chosen");
  }};
  front->command(end);
  play(false);
  play(true);                                                                  // Its choice is still the one shown.
  require(!front->options().last_mission && !game::preferences::load(scratch / "redux.cfg").last_mission, "a game for two is kept to fly again");
  require(career.pilots().empty() && career.theatres().empty(), "a game for two wrote to the careers");

  // Training, flown before a game for two, is what flies again after it.
  if(classic) return;
  front->command(cancel);
  front->character('m');
  front->character('t');
  front->character('f');
  auto const trained{front->take_launch()};
  require(trained && trained->training, "the training mission did not start");
  front->begin_flight();
  front->finish_sortie({});
  while(front->current_page() != game::interface_page::menu) front->command(accept);
  auto const last{front->options().last_mission};
  require(last && last->training(), "the training mission is not kept to fly again");
  front->character('r');
  front->command(home);
  for(int n{0}; n != 3; ++n) front->command(next);
  front->command(accept);
  require(front->current_page() == game::interface_page::documentation, "the right arrow does not go between the high scores and the manual beside them");
  front->command(cancel);
  front->command(end);
  play(true);
  require(front->options().last_mission == last && game::preferences::load(scratch / "redux.cfg").last_mission == last, "a game for two changed what flies again");
  front->command(cancel);
  front->command(accept);
  auto const again{front->take_launch()};
  require(again && again->training && !again->two_players, "the main menu does not fly the mission before a game for two again");
}

void check_end_keys(corncob::resources::geometry_bank const &geometry, corncob::resources::collection const &assets, std::filesystem::path const &scratch) {
  /// At a match's end the keyboard's P begins another and Escape leaves; before it both show the menu
  namespace keys = corncob::platform::key;
  using enum game::interface_page;
  game::campaign_store career{scratch};
  auto session{std::make_unique<game::session>(geometry, world::load_theatre(game::two_player_world))};
  game::begin_two_players(*session);
  auto const front{std::make_unique<game::front_end>(assets, career, true)};
  bool sound{false};
  game::key_state state{session, *front, sound};
  auto press{[&](int const key){
    front->begin_flight();
    game::handle_key(state, key, corncob::platform::key_action::release, 0);
  }};
  for(int const key : {static_cast<int>(keys::escape), static_cast<int>(keys::letter('P'))}) {
    press(key);
    require(front->current_page() == menu && !front->take_finish() && !session->is_paused(), "a key ended or paused a match that goes on");
  }
  auto lose{[&]{
    for(unsigned int round{0}; round != game::dogfight::wins_needed; ++round) {
      session->press(game::action::eject);
      for(unsigned int step{0}; step <= game::dogfight::wait; ++step) session->advance({});
    }
  }};
  lose();
  require(session->contest()->over(), "five losses did not end the match");
  press(keys::escape);
  require(front->take_finish(), "Escape does not leave once a match is over");
  // A mouse button held since before the end does nothing when it is let go; pressed again, it does what it is bound to.
  auto &controls{front->options().bindings};
  auto const pause{std::ranges::find(controls, game::control_id::pause, &game::control_binding::id)};
  int const bound{std::exchange(pause->mouse, 3)};
  auto button{[&](corncob::platform::key_action const change){
    front->begin_flight();
    game::handle_button(state, 3, change);
  }};
  state.consumed_button_releases.set(3);
  button(corncob::platform::key_action::release);
  require(session->contest()->over(), "a mouse button held as a match ended began another");
  button(corncob::platform::key_action::press);
  require(session->contest()->over(), "a mouse button acts before it is let go");
  button(corncob::platform::key_action::release);
  require(!session->contest()->over(), "a mouse button does not begin another match");
  pause->mouse = bound;
  lose();
  press(keys::letter('P'));
  require(front->current_page() == flight && !session->contest()->over() && !session->is_paused(), "P does not begin another match");
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  std::filesystem::path const scratch{argc == 2 ? argv[1] : ""};
  if(scratch.filename() != "split-screen-checks") throw std::invalid_argument{"split_screen_checks requires a scratch directory named split-screen-checks"};
  corncob::resources::geometry_bank geometry{corncob::resources::engine_data_asset()};
  corncob::resources::collection const assets{corncob::resources::front_end_asset()};
  check_sharing();
  check_pads(geometry);
  check_start(geometry);
  check_picture(geometry, assets);
  check_failure(geometry, assets);
  check_readings(geometry, assets);
  check_other(geometry);
  check_parachute(geometry, assets);
  check_menu(assets, scratch, false);
  check_menu(assets, scratch, true);
  check_end_keys(geometry, assets, scratch);
  std::cout << "Two players share one screen, each with their own controller, view and readings" << std::endl;
  return EXIT_SUCCESS;
}
