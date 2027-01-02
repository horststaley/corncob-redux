// The mall's two missions on foot, Lost Presents and Parked Saucer: their rules and how a career keeps them, and both played
// by the player's own controls, won and left unfinished, at a walk and with time passing fast.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <iterator>
#include <numbers>
#include <optional>
#include <queue>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/campaign.h"
#include "game/front_end.h"
#include "game/session.h"
#include "game/tower_briefing.h"
#include "maths/integer.h"
#include "platform/storage.h"
#include "resources/airfield_survey.h"
#include "resources/assets.h"
#include "resources/geometry_bank.h"
#include "resources/radio_messages.h"
#include "resources/world_scenery.h"
#include "world/errands.h"
#include "world/saucer_posts.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace resources = corncob::resources;
namespace world = corncob::world;
using resources::radio_notice;
using world::errand;
using world::object_type;
using world::saucer_posts;

std::string_view constexpr mall_name{"other_worlds/snowmall"};
double constexpr frame{1.0 / 60};
double constexpr metre{1'600};                                                 // The mall's, in positions' units.

void require(bool const value, std::string const &message) {
  if(!value) throw std::runtime_error{message};
}
double distance(maths::world_position const &a, maths::world_position const &b) {
  return std::hypot(static_cast<double>(b.x) - a.x, static_cast<double>(b.y) - a.y);
}
world::mission_start mission(world::theatre const &theatre, errand const which) {
  auto const found{std::ranges::find(theatre.missions, which, &world::mission_start::sends_on)};
  require(found != theatre.missions.end(), "a mission is missing from the mall");
  return *found;
}
std::vector<world::placed_object> things(world::theatre const &theatre, errand const which) {
  std::vector<world::placed_object> result;
  std::ranges::copy_if(theatre.objects, std::back_inserter(result), [&](auto const &object){
    return object.has(world::object_flag::present) && world::errand_of(theatre, object) == which;
  });
  return result;
}
std::vector<world::placed_object> saucers(world::theatre const &theatre) {
  std::vector<world::placed_object> result;
  std::ranges::copy_if(theatre.objects, std::back_inserter(result), [](auto const &object){
    return object.type == object_type::objective_saucer && object.has(world::object_flag::present);
  });
  return result;
}
std::vector<uint8_t> written(std::vector<world::placed_object> const &objects) {
  world::theatre theatre;
  theatre.objects = objects;
  return world::encode_theatre(theatre);
}

// The ways round everything solid on the ground, on a grid of the mall's metres.
class ways {
private:
  static int constexpr west{-230}, south{-560}, columns{571}, rows{831};
  std::vector<bool> blocked;

  static int cell(double const x, double const y) {
    return (static_cast<int>(std::lround(y)) - south) * columns + static_cast<int>(std::lround(x)) - west;
  }
  static vec2<double> in_metres(maths::world_position const &position) {
    return {(position.x - 950'000) / metre, (position.y - 1'280'000) / metre};
  }

  // The open place nearest to one, which may itself be taken up, as by the tree.
  int open_by(maths::world_position const &position) const {
    auto const place{in_metres(position)};
    int best{cell(place.x, place.y)};
    double nearest{1e18};
    for(int y{-14}; y <= 14; ++y) {
      for(int x{-14}; x <= 14; ++x) {
        int const at{cell(place.x + x, place.y + y)};
        if(!blocked[static_cast<size_t>(at)] && std::hypot(x, y) < nearest) {
          nearest = std::hypot(x, y);
          best = at;
        }
      }
    }
    return best;
  }

public:
  explicit ways(world::theatre const &theatre) : blocked(static_cast<size_t>(columns) * rows) {
    double constexpr room{0.6};
    for(auto const &box : resources::solid_boxes(*theatre.scenery)) {
      if(box.camera_only || box.low.z >= 2'800 || box.high.z <= 0) continue;
      auto const low{in_metres(box.low)};
      auto const high{in_metres(box.high)};
      for(int y{std::max(south, static_cast<int>(std::ceil(low.y - room)))}; y <= std::min(south + rows - 1, static_cast<int>(std::floor(high.y + room))); ++y) {
        for(int x{std::max(west, static_cast<int>(std::ceil(low.x - room)))}; x <= std::min(west + columns - 1, static_cast<int>(std::floor(high.x + room))); ++x) {
          blocked[static_cast<size_t>(cell(x, y))] = true;
        }
      }
    }
  }
  // Whether a straight line along one axis is open.
  bool clear(maths::world_position const &from, maths::world_position const &to) const {
    auto const a{in_metres(from)};
    auto const b{in_metres(to)};
    for(double at{0}; at <= 1; at += 0.05) {
      if(blocked[static_cast<size_t>(cell(std::lerp(a.x, b.x, at), std::lerp(a.y, b.y, at)))]) return false;
    }
    return true;
  }
  // The corners of a way from one place to another; empty if there is none on the ground.
  std::vector<maths::world_position> between(maths::world_position const &from, maths::world_position const &to) const {
    int const first{open_by(from)};
    int const last{open_by(to)};
    std::vector<double> best(blocked.size(), 1e18);
    std::vector<int> before(blocked.size(), -1);
    std::priority_queue<std::pair<double, int>, std::vector<std::pair<double, int>>, std::greater<>> open;
    best[static_cast<size_t>(last)] = 0;
    open.push({0, last});
    while(!open.empty()) {
      auto const [cost, at]{open.top()};
      open.pop();
      if(at == first) break;
      if(cost > best[static_cast<size_t>(at)]) continue;
      int const x{at % columns};
      int const y{at / columns};
      for(int dy{-1}; dy <= 1; ++dy) {
        for(int dx{-1}; dx <= 1; ++dx) {
          if((dx == 0 && dy == 0) || x + dx < 0 || x + dx >= columns || y + dy < 0 || y + dy >= rows) continue;
          int const next{at + dy * columns + dx};
          if(blocked[static_cast<size_t>(next)] || blocked[static_cast<size_t>(at + dx)] || blocked[static_cast<size_t>(at + dy * columns)]) continue;
          double const total{cost + std::hypot(dx, dy)};
          if(total >= best[static_cast<size_t>(next)]) continue;
          best[static_cast<size_t>(next)] = total;
          before[static_cast<size_t>(next)] = at;
          open.push({total, next});
        }
      }
    }
    std::vector<maths::world_position> result;
    if(best[static_cast<size_t>(first)] >= 1e18) return result;
    for(int at{first}; at != -1; at = before[static_cast<size_t>(at)]) {
      result.push_back({950'000 + static_cast<int32_t>((at % columns + west) * metre), 1'280'000 + static_cast<int32_t>((at / columns + south) * metre), 720});
    }
    return result;
  }
};

// How the player turns: with keys or a stick, or by dragging a finger or moving a mouse.
enum class hand {
  keys,
  drag,
};
class walker {
private:
  game::session &flight;
  ways const &around;
  hand turns;
  bool fast;
  double clock{0};

public:
  std::vector<radio_notice> heard;
  double walked{0};                                                            // Seconds of the game's time.

  walker(game::session &flight, ways const &around, hand const turns = hand::keys, bool const fast = false) :
    flight{flight}, around{around}, turns{turns}, fast{fast} {
    flight.update_frame(clock, {});
    listen();
  }
  void listen() {
    if(auto const notice{flight.take_radio()}) heard.push_back(*notice);
  }
  void step(game::input_state const &input, bool const hurry = false) {
    clock += frame;
    walked += flight.update_frame(clock, input, hurry);
    listen();
    require(!flight.finished(), "a walker on a mission on foot is lost: " + flight.message());
  }
  void wait(double const seconds) {
    for(double waited{0}; waited < seconds; waited += frame) step({});
  }
  // Walks to a place, round what is in the way, until it is this near or `done` says so.
  template<typename condition> void go(maths::world_position const &place, double const near, condition const &done) {
    auto const way{around.between(flight.pilot().position, place)};
    require(!way.empty(), "a place can't be walked to");
    size_t next{0};
    double const given_up{walked + 600};
    while(distance(flight.pilot().position, place) > near && !done()) {
      require(walked < given_up, "a walker is stuck");
      auto const &here{flight.pilot()};
      while(next + 1 < way.size() && distance(here.position, way[next]) < 2 * metre) ++next;
      double const bearing{std::atan2(static_cast<double>(way[next].y) - here.position.y, static_cast<double>(way[next].x) - here.position.x)};
      int const off{maths::word(static_cast<int32_t>(std::lround(bearing * 32'768 / std::numbers::pi)) - here.attitude.heading)};
      game::input_state input;
      if(turns == hand::keys) {
        if(std::abs(off) > 400) input.stick.roll = off > 0 ? -512 : 512;
      } else {
        input.look_yaw = static_cast<int16_t>(std::clamp(off, -900, 900));
      }
      bool const facing{std::abs(off) < 1'500};
      input.walk_forward = facing || (!fast && std::abs(off) < 6'000);
      step(input, fast && facing);
    }
  }
  void go(maths::world_position const &place, double const near) {
    go(place, near, []{return false;});
  }
  bool told(radio_notice const notice) const {
    return std::ranges::contains(heard, notice);
  }
};
std::string guide_words(game::session const &flight) {
  auto const camera{flight.render_camera()};
  return camera.guide ? camera.guide->words : std::string{};
}

// A flight that began aboard, and is in the air over the mall.
void fly(game::session &flight) {
  flight.relocate(flight.world().missions.front());
  require(flight.player() == game::player_mode::in_aircraft && !flight.craft().on_ground, "a flight doesn't begin in the air");
  for(unsigned int n{0}; n != 30; ++n) flight.advance_time({}, frame);
}

void place_checks() {
  // The mall alone has errands: eight presents and a saucer, on open ground, and two starts on foot by the mall's middle.
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      auto const loaded{world::load_theatre(definition.name)};
      bool const mall{definition.name == mall_name};
      require(loaded.errands.set == mall && world::errands_left(loaded) == (mall ? 2u : 0u), "a world has another's errands: " + std::string{definition.name});
      require(std::ranges::count_if(loaded.missions, [](auto const &start){return start.sends_on != errand::none;}) == (mall ? 2 : 0),
              "a world's mission starts on foot: " + std::string{definition.name});
      if(!mall) require(world::presents_left(loaded) == 0 && !world::parked_saucer(loaded) && !world::at_tree(loaded, {0, 0, 0}), "another world has a present");
    }
  }
  auto const mall{world::load_theatre(mall_name)};
  require(mall.missions.size() == 3 && mall.missions[0].sends_on == errand::none && mall.missions[1].title == "Lost Presents"
    && mall.missions[1].sends_on == errand::lost_presents && mall.missions[2].title == "Parked Saucer" && mall.missions[2].sends_on == errand::parked_saucer,
    "the mall's missions aren't the three there are");
  require(resources::survey_airfield(mall).objectives == 7, "the menus don't count the mall's seven objectives");
  game::tower_briefing const tower{mall.briefing};
  unsigned int starts{0};
  for(unsigned int line{0}; line != tower.lines().size(); ++line) {
    if(auto const start{tower.start_on(line)}) require(start->title == mall.missions.at(starts).title && start->sends_on == mall.missions[starts++].sends_on, "the tower sends a mission elsewhere");
  }
  require(starts == 3, "the tower doesn't list the mall's missions");
  auto const &scenery{*mall.scenery};
  require(std::ranges::any_of(scenery.pieces, [&](auto const &piece){
    return scenery.models[piece.model].name == "tree_tiers" && piece.position.x == mall.errands.tree.x && piece.position.y == mall.errands.tree.y;
  }), "the presents' tree isn't the tree");
  auto const presents{things(mall, errand::lost_presents)};
  require(presents.size() == 8 && things(mall, errand::parked_saucer).size() == 1, "the mall hasn't eight presents and one saucer on the ground");
  // At the longest step of fast forward, a walker is still many steps within reach of whatever they walk up to.
  double constexpr longest_step{249.5 * game::timing::maximum_step / game::timing::seconds_per_step};
  require(mall.errands.present_reach > longest_step * 10 && mall.errands.tree_reach > longest_step * 10, "fast forward steps over a present");
  ways const around{mall};
  for(auto const which : {errand::lost_presents, errand::parked_saucer}) {
    auto const start{mission(mall, which)};
    require(std::hypot(start.position.x - 950'000.0, start.position.y - 1'280'000.0) < 50 * metre, "a mission on foot doesn't start by the mall's middle");
    for(auto const &thing : things(mall, which)) {
      require(!around.between(start.position, thing.position).empty(), "what a mission is about can't be walked to");
      require(!world::at_tree(mall, thing.position), "a present is at the tree before it is found");
    }
  }
  for(size_t a{0}; a != presents.size(); ++a) {
    for(size_t b{0}; b != a; ++b) require(distance(presents[a].position, presents[b].position) > 30 * metre, "two presents lie together");
  }
  auto const post{things(mall, errand::parked_saucer).front().position};
  for(auto const &saucer : saucers(mall)) require(distance(post, saucer.position) > 80 * metre, "the parked saucer is under one that sleeps");
  require(!mall.briefing.contains("Santa") && !mall.briefing.contains("child"), "the missions bring the mall's people into them");
}

void rule_checks() {
  auto const mall{world::load_theatre(mall_name)};
  auto const presents{things(mall, errand::lost_presents)};
  auto flown{mall};
  // The nearest, and the first of two as near; picked up within reach alone, its edge included.
  auto const reach{mall.errands.present_reach};
  for(auto const &present : presents) {
    auto place{present.position};
    place.z = 720;
    auto const nearest{world::nearest_present(mall, place)};
    require(nearest && mall.objects[*nearest].position == present.position, "a present by the player isn't the nearest");
    place.x += reach + 1;
    require(!world::take_present(flown, place), "a present is picked up from too far off");
    place.x -= 1;
    place.z = reach + 1;
    require(!world::take_present(flown, place), "a present is picked up from a roof");
    place.z = 720;
    require(world::take_present(flown, place) && !world::take_present(flown, place), "a present in reach isn't picked up once");
  }
  require(world::presents_left(flown) == 0 && !world::nearest_present(flown, {0, 0, 0}) && world::errands_left(flown) == 2, "presents picked up are still there");
  auto twins{mall};
  twins.objects = {presents[0], presents[1]};
  twins.objects[1].position = twins.objects[0].position;
  require(world::nearest_present(twins, {0, 0, 0}) == 0u, "the nearer of two presents as near isn't the first");
  // At the tree, and by the saucer, up to their reach.
  maths::world_position by{mall.errands.tree.x, mall.errands.tree.y + mall.errands.tree_reach, 720};
  require(world::at_tree(mall, by) && !world::at_tree(mall, {by.x, by.y + 1, by.z}), "the tree's reach isn't its reach");
  by = things(mall, errand::parked_saucer).front().position;
  by.y -= mall.errands.blast_reach;
  require(world::blast_reaches(mall, by) && !world::blast_reaches(mall, {by.x, by.y - 1, by.z}), "the blast's reach isn't its reach");
  // Each is finished by itself, and leaves nothing of itself and everything else.
  for(auto const which : {errand::lost_presents, errand::parked_saucer}) {
    auto const other{which == errand::lost_presents ? errand::parked_saucer : errand::lost_presents};
    auto done{mall};
    world::finish_errand(done, which);
    require(world::errand_done(done, which) && !world::errand_done(done, other) && world::errands_left(done) == 1, "finishing one mission finishes another");
    require(things(done, which).empty() && written(things(done, other)) == written(things(mall, other)), "a finished mission leaves something, or takes another's");
    require(done.objects.size() == mall.objects.size() && saucers(done).size() == 5, "a finished mission takes the world's other objects");
  }
  for(auto const none : {errand::none, static_cast<errand>(3), static_cast<errand>(200)}) {
    auto same{mall};
    same.tiles[1].storage_flags = 0xfc;
    auto const before{world::encode_theatre(same)};
    world::finish_errand(same, none);
    require(world::encode_theatre(same) == before && !world::errand_done(same, none), "what is no mission is finished");
  }
  // Put back with the presents first, however the original has them.
  auto mixed{mall};
  std::ranges::reverse(mixed.objects);
  auto restored{mall};
  world::settle_errands(restored, mixed);
  auto expected{things(mixed, errand::lost_presents)};
  expected.append_range(things(mixed, errand::parked_saucer));
  require(written({restored.objects.end() - 9, restored.objects.end()}) == written(expected), "the missions' things aren't put back in their order");
  // A saved mall: whichever are done, and whatever became of what is left, the next flight finds the rest as it began.
  for(unsigned int mask{0}; mask != 4; ++mask) {
    auto saved{mall};
    if((mask & 1u) != 0) world::finish_errand(saved, errand::lost_presents);
    if((mask & 2u) != 0) world::finish_errand(saved, errand::parked_saucer);
    for(auto const &present : {presents[1], presents[6]}) world::take_present(saved, {present.position.x, present.position.y, 720});
    auto const loaded_from{world::decode_theatre(world::encode_theatre(saved))};
    auto settled{loaded_from};
    world::settle_errands(settled, mall);
    require(settled.errands.set && world::errands_left(settled) == 2u - static_cast<unsigned int>(std::popcount(mask)), "a saved mission is forgotten");
    for(auto const which : {errand::lost_presents, errand::parked_saucer}) {
      bool const done{(mask & (which == errand::lost_presents ? 1u : 2u)) != 0};
      require(written(things(settled, which)) == written(done ? std::vector<world::placed_object>{} : things(mall, which)), "an unfinished mission doesn't begin again whole, or a won one comes back");
    }
    auto again{settled};
    world::settle_errands(again, mall);
    require(world::encode_theatre(again) == world::encode_theatre(settled), "settling a saved mall twice changes it");
  }
  for(std::string_view const name : {"other_worlds/flatland", "other_worlds/cobworks", "white_sands"}) {
    auto const original{world::load_theatre(name)};
    auto saved{original};
    saved.tiles[1].storage_flags ^= 3;
    saved.empty_slots.assign(1, 5);
    auto const before{world::encode_theatre(saved)};
    world::settle_errands(saved, original);
    world::finish_errand(saved, errand::lost_presents);
    require(world::encode_theatre(saved) == before && saved.empty_slots.size() == 1 && !saved.errands.set, "errands change another world");
  }
}

world::theatre before_the_errands(world::theatre const &mall) {
  /// The mall as a career saved it before it had missions on foot, with two saucers shot down and an aircraft wrecked
  auto old{mall};
  std::erase_if(old.objects, [&](auto const &object){return world::errand_of(mall, object) != errand::none;});
  for(unsigned int n{0}; n != 2; ++n) old.objects.erase(std::ranges::find(old.objects, object_type::objective_saucer, &world::placed_object::type));
  auto const parked{std::ranges::find(old.objects, object_type::aircraft, &world::placed_object::type)};
  parked->flags = static_cast<uint16_t>((parked->flags | 0x104u) & ~8u);
  return old;
}
void career_checks(std::filesystem::path const &directory) {
  std::filesystem::remove_all(directory);
  auto const mall{world::load_theatre(mall_name)};
  auto const file{directory / "other_worlds" / "THT" / "1.THT"};
  auto open{[&]{
    game::campaign_store campaign{directory};
    campaign.select_campaign(world::campaign_id::other_worlds);
    if(!campaign.pilots().empty()) campaign.activate(0);
    return campaign;
  }};
  auto remaining{[](game::campaign_store const &campaign){
    auto const theatres{campaign.theatres()};
    auto const found{std::ranges::find(theatres, mall_name, &game::saved_theatre::definition)};
    require(found != theatres.end(), "a career lost the mall");
    return static_cast<int>(found->objectives_remaining);
  }};
  game::sortie_statistics visit;
  visit.mark(game::sortie_status::home);
  visit.kla_kills[1] = 3;
  auto const old{before_the_errands(mall)};
  {
    auto campaign{open()};
    campaign.create_pilot("Walker");
    campaign.finish_sortie(mall_name, old, visit);
  }
  auto const saved{corncob::platform::read_binary(file)};
  auto const score{open().active_pilot()->career_score()};
  {
    auto campaign{open()};
    require(remaining(campaign) == 5, "the menus don't offer an older mall career its three saucers and two missions on foot");
    require(corncob::platform::read_binary(file) == saved && campaign.active_pilot()->career_score() == score, "opening a menu changes an older mall career");
    auto loaded{campaign.load_world(mall_name)};
    require(loaded && world::errands_left(*loaded) == 2 && things(*loaded, errand::lost_presents).size() == 8 && things(*loaded, errand::parked_saucer).size() == 1,
            "an older mall career isn't given the missions on foot");
    require(saucers(*loaded).size() == 3, "an older mall career gets back saucers it had shot down");
    auto rest{[](world::theatre const &theatre){
      auto objects{theatre.objects};
      std::erase_if(objects, [&](auto const &object){return object.type == object_type::objective_saucer || world::errand_of(theatre, object) != errand::none;});
      return written(objects);
    }};
    require(rest(*loaded) == rest(old), "an older mall career loses what it had");
    // half the presents found, and the sortie ended
    for(unsigned int n{0}; n != 4; ++n) world::take_present(*loaded, {things(*loaded, errand::lost_presents).front().position});
    campaign.finish_sortie(mall_name, *loaded, visit);
  }
  {
    auto campaign{open()};
    auto loaded{campaign.load_world(mall_name)};
    require(remaining(campaign) == 5 && things(*loaded, errand::lost_presents).size() == 8, "an unfinished mission on foot doesn't begin again whole");
    world::finish_errand(*loaded, errand::parked_saucer);
    campaign.finish_sortie(mall_name, *loaded, visit);
  }
  for(unsigned int flight{0}; flight != 2; ++flight) {
    auto campaign{open()};
    auto const loaded{campaign.load_world(mall_name)};
    require(remaining(campaign) == 4 && world::errand_done(*loaded, errand::parked_saucer) && things(*loaded, errand::parked_saucer).empty()
      && things(*loaded, errand::lost_presents).size() == 8, "a career doesn't keep which mission on foot it won");
    campaign.finish_sortie(mall_name, *loaded, visit);
  }
  {
    auto campaign{open()};
    auto loaded{campaign.load_world(mall_name)};
    world::finish_errand(*loaded, errand::lost_presents);
    std::erase_if(loaded->objects, [](auto const &object){return object.type == object_type::objective_saucer;});
    campaign.finish_sortie(mall_name, *loaded, visit);
    require(remaining(campaign) == 0, "a mall with everything done has something left");
    // someone without a career, whose world is kept only in memory
    campaign.deactivate();
    campaign.open_theatre(mall_name, mall);
    auto flown{mall};
    world::finish_errand(flown, errand::lost_presents);
    flown.objects.erase(std::ranges::find(flown.objects, object_type::saucer, &world::placed_object::type));
    flown.set_saucers(saucer_posts::undisturbed);
    campaign.finish_sortie(mall_name, flown, visit);
    auto const trainee{campaign.load_world(mall_name)};
    require(trainee && world::errand_done(*trainee, errand::lost_presents) && things(*trainee, errand::parked_saucer).size() == 1 && trainee->saucers == saucer_posts::asleep,
            "a trainee's mall isn't put in order");
    require(campaign.theatres().front().objectives_remaining == 6, "a trainee's menus count other missions than are left");
  }
  std::filesystem::remove_all(directory);
}

// What a start must cost nobody: an aircraft, a life, points, or a mark against the sortie.
void unharmed(game::session const &flight, int32_t const score, std::string const &from) {
  auto const result{flight.results()};
  require(result.aircraft_lost == 0 && result.maximum_damage == 0 && !flight.finished(), "starting on foot " + from + " costs an aircraft");
  for(auto const flag : {game::sortie_status::killed, game::sortie_status::ejected, game::sortie_status::crashed_away, game::sortie_status::crashed_home}) {
    require(!result.has(flag), "starting on foot " + from + " is held against the pilot");
  }
  require(game::calculate_score(result, game::score_context::campaign) >= score, "starting on foot " + from + " costs points");
  // the aircraft stands whole, and clear of the others if it was brought back
  unsigned int standing{0};
  auto const snapshot{flight.snapshot()};
  for(auto const &object : snapshot.objects) {
    if(object.type != object_type::aircraft) continue;
    ++standing;
    require((object.flags & 0x104u) == 0 && object.position.z == 720, "an aircraft is left in the air, or wrecked, " + from);
    for(auto const &other : snapshot.objects) {
      require(from == "from the runway" || &other == &object || other.type != object_type::aircraft || distance(other.position, object.position) > 3'000, "two aircraft stand in one place " + from);
    }
  }
  require(standing == 4 || standing == 5, "an aircraft is missing " + from);
}
void start_checks(resources::geometry_bank const &geometry) {
  auto const mall{world::load_theatre(mall_name)};
  for(auto const which : {errand::lost_presents, errand::parked_saucer}) {
    auto const start{mission(mall, which)};
    auto there{[&](game::session const &flight, std::string const &from){
      require(flight.player() == game::player_mode::on_foot && flight.pilot().position == start.position && flight.pilot().standing && flight.pilot().attitude.heading == start.heading
        && !flight.remote_control(), "a mission doesn't start on foot " + from);
      require(flight.on_errand() == which && flight.supply().charge_available && !guide_words(flight).empty(), "a mission doesn't begin " + from);
    }};
    {
      // from the air, then back to the same aircraft later
      game::session flight{geometry, mall, true};
      fly(flight);
      require(!flight.render_camera().guide && flight.may_start_at(start), "an aircraft has a walker's guide");
      auto const score{game::calculate_score(flight.results(), game::score_context::campaign)};
      flight.relocate(start);
      there(flight, "from the air");
      for(unsigned int n{0}; n != 120; ++n) flight.advance_time({}, frame);
      unharmed(flight, score, "from the air");
      require(flight.craft().velocity == maths::fixed_vector{0, 0, 0} && flight.craft().on_ground, "an aircraft left for a mission on foot flies on");
    }
    {
      game::session flight{geometry, mall, true};
      for(unsigned int n{0}; n != 60; ++n) flight.advance_time({}, frame);
      auto const score{game::calculate_score(flight.results(), game::score_context::campaign)};
      auto const place{flight.craft().position};
      flight.relocate(start);
      there(flight, "from the runway");
      unharmed(flight, score, "from the runway");
      require(flight.craft().position == place, "an aircraft that stands is moved");
    }
    {
      // taxiing
      game::session flight{geometry, mall, true};
      for(unsigned int n{0}; n != 9; ++n) flight.press(game::action::throttle_up);
      for(unsigned int n{0}; n != 60; ++n) flight.advance_time({}, frame);
      require(flight.craft().velocity != maths::fixed_vector{0, 0, 0}, "an aircraft doesn't roll");
      flight.relocate(start);
      there(flight, "while taxiing");
      for(unsigned int n{0}; n != 120; ++n) flight.advance_time({}, frame);
      unharmed(flight, 0, "while taxiing");
    }
    {
      // on foot from a free flight's start, falling from an aircraft that flies on, and a second time
      game::session flight{geometry, mall};
      flight.advance_time({}, frame);
      require(flight.may_start_at(start) && (flight.player() == game::player_mode::in_aircraft || !flight.may_start_at(mall.missions.front())), "someone on foot can't start a mission on foot");
      flight.relocate(start);
      there(flight, "on foot");
      unharmed(flight, 0, "on foot");
      flight.relocate(start);
      there(flight, "again");
      game::session falling{geometry, mall, true};
      fly(falling);
      falling.press(game::action::eject);
      for(unsigned int n{0}; n != 10; ++n) falling.advance_time({}, frame);
      require(falling.player() == game::player_mode::on_foot && !falling.pilot().standing, "a pilot doesn't fall");
      falling.relocate(start);
      there(falling, "in a fall");
      for(unsigned int n{0}; n != 120; ++n) falling.advance_time({}, frame);
      require(!falling.finished() && falling.results().aircraft_lost == 0 && falling.craft().on_ground, "a pilot taken out of a fall loses something");
    }
    {
      // one that is won stays won: the player is told, and stays where they are
      auto done{mall};
      world::finish_errand(done, which);
      game::session flight{geometry, done, true};
      fly(flight);
      flight.take_radio();
      flight.relocate(start);
      require(flight.player() == game::player_mode::in_aircraft && flight.on_errand() == errand::none && flight.take_radio() == radio_notice::errand_over, "a won mission starts again");
    }
    {
      // two players have no errands
      game::session flight{geometry, mall, true};
      flight.add_second_player({mall.start.x, mall.start.y + 20'000, 720}, {});
      flight.relocate(start);
      flight.advance_time({}, frame);
      require(flight.player() == game::player_mode::in_aircraft && flight.on_errand() == errand::none, "two players go on a mission on foot");
    }
  }
}

void briefing_checks(std::filesystem::path const &directory) {
  // The paused mission page sends a player on foot on both missions on foot, and only an aircraft into the air, by its keys: laid
  // out as a phone's is, and as a computer's.
  auto const mall{world::load_theatre(mall_name)};
  std::filesystem::remove_all(directory);
  game::campaign_store career{directory};
  resources::collection const assets{resources::front_end_asset()};
  for(bool const aboard : {true, false}) {
    for(bool const phone : {true, false}) {
      game::front_end front{assets, career, true};
      if(phone) front.use_screen({.height{402}, .across{874}, .down{402}, .thumb{44}, .width{874}});
      std::vector<errand> sent;
      for(unsigned int downs{0}; downs != 80; ++downs) {
        front.begin_flight();
        front.show_intelligence(mall, game::tower_briefing::central_airfield, aboard);
        for(unsigned int n{0}; n != downs; ++n) front.command(game::interface_command::down);
        front.command(game::interface_command::accept);
        auto const start{front.take_relocation()};
        if(start && !std::ranges::contains(sent, start->sends_on)) sent.push_back(start->sends_on);
      }
      for(auto const which : {errand::lost_presents, errand::parked_saucer}) {
        require(std::ranges::contains(sent, which), "the mission page sends nobody on a mission on foot");
      }
      require(std::ranges::contains(sent, errand::none) == aboard, "the mission page sends someone on foot into the air, or nobody aboard");
      // as the simulator's run presses for its still of it
      front.begin_flight();
      front.show_intelligence(mall, game::tower_briefing::central_airfield, aboard);
      front.command(game::interface_command::page_down);
      front.command(game::interface_command::accept);
      auto const next{front.take_relocation()};
      require(next && next->sends_on == errand::lost_presents, "a page down the mission page isn't Lost Presents");
    }
  }
  std::filesystem::remove_all(directory);
}

// Holds an aircraft's nose at something ahead of it, above or below, and shoots at it or not.
game::input_state nose_at(game::session const &flight, maths::world_position const &target, bool const shooting) {
  auto const &craft{flight.craft()};
  double const up{std::atan2(static_cast<double>(target.z) - craft.position.z, std::max(1.0, distance(target, craft.position)))};
  game::input_state input;
  input.stick.pitch = static_cast<int16_t>(std::clamp((up + maths::word(craft.attitude.pitch) * std::numbers::pi / 32'768) * 1'600, -200.0, 200.0));
  input.weapons.cannon = shooting;
  return input;
}

void fight_checks(resources::geometry_bank const &geometry) {
  // In the middle of Present Danger, a mission on foot sends the saucers that are left back to sleep: what was shot down
  // stays down, what was hurt stays hurt, and nothing flies after the walker.
  auto const mall{world::load_theatre(mall_name)};
  auto const posts{saucers(mall)};
  ways const around{mall};
  unsigned int down{0};
  unsigned int hurt{0};
  for(size_t target{0}; target != posts.size(); ++target) {
    for(auto const &[away, shooting] : {std::pair{30'000, false}, {60'000, true}, {110'000, true}}) {
      // at one of them from the west, shooting until it is hit or flying into it, and on for a while with all awake
      game::session flight{geometry, mall, true};
      flight.set_invincible(true);
      auto start{mall.missions.front()};
      start.position = {posts[target].position.x - away, posts[target].position.y, posts[target].position.z};
      start.heading = 0;
      flight.relocate(start);
      for(double time{0}; time < 8 && flight.world().saucers == saucer_posts::asleep; time += frame) {
        flight.advance_time(nose_at(flight, posts[target].position, shooting), frame);
      }
      if(flight.world().saucers != saucer_posts::awake) continue;
      for(double time{0}; time < 9 && !flight.finished(); time += frame) flight.advance_time({}, frame);
      if(flight.finished()) continue;
      auto const before{flight.world().objects};
      auto const completed{flight.statistics().objectives_completed};
      size_t const left{saucers(flight.world()).size()};
      flight.relocate(mission(mall, errand::lost_presents));
      require(saucers(flight.world()).size() == left && flight.statistics().objectives_completed == completed && resources::survey_airfield(flight.world()).objectives == left + 2
        && completed == 5 - left, "a mission on foot changes how many saucers are left");
      for(size_t n{0}; n != before.size(); ++n) {
        if(before[n].type != object_type::objective_saucer || !before[n].has(world::object_flag::present)) continue;
        auto const &after{flight.world().objects[n]};
        require(after.health == before[n].health, "a mission on foot mends a saucer");
        require(after.velocity == maths::fixed_vector{0, 0, 0} && std::ranges::contains(posts, after.position, &world::placed_object::position), "a saucer isn't back at its post");
        if(after.health < geometry.definition(after.type).hit_points) ++hurt;
      }
      if(left < 5) ++down;
      auto const asleep{saucers(flight.world())};
      walker player{flight, around};
      game::input_state aim;
      aim.stick.pitch = 512;
      aim.weapons.gun = true;
      for(double time{0}; time < 3; time += frame) {
        player.step(aim);
        require(flight.world().saucers == saucer_posts::undisturbed, "the saucers wake a walker");
        require(std::ranges::none_of(flight.world().objects, [](auto const &object){return object.type == object_type::kla && object.has(world::object_flag::present);}), "a KLA goes after a walker");
      }
      auto const still{saucers(flight.world())};
      for(size_t n{0}; n != still.size(); ++n) require(still[n].position == asleep[n].position && still[n].health == asleep[n].health, "a saucer sent back to sleep moves, or is hit");
      require(saucers(flight.snapshot()).size() == left, "a sortie's end loses saucers");
    }
  }
  require(down >= 2 && hurt >= 2, "no flight shoots a saucer down, or hurts one: " + std::to_string(down) + ", " + std::to_string(hurt));
}

// The mall for someone who arrives on foot, at this place.
world::theatre walked_into(world::theatre const &mall, maths::world_position const &place) {
  auto world{mall};
  world.start = place;
  std::erase_if(world.objects, [](auto const &object){return object.type == object_type::aircraft || object.type == object_type::control_tower || object.type == object_type::tower_doorway;});
  return world;
}

void together_checks(resources::geometry_bank const &geometry) {
  // Winning one mission leaves the other, if it was begun, as it was: its guide, its charges and the sleeping saucers. Here
  // only one present is lost, to be quick about it.
  auto mall{world::load_theatre(mall_name)};
  ways const around{mall};
  auto const present{things(mall, errand::lost_presents).front()};
  std::erase_if(mall.objects, [&](auto const &object){return object.type == present.type && object.position != present.position;});
  auto const post{things(mall, errand::parked_saucer).front().position};
  maths::world_position const tree{mall.errands.tree.x, mall.errands.tree.y, 0};
  for(auto const started : {errand::lost_presents, errand::parked_saucer}) {
    game::session flight{geometry, mall};
    walker player{flight, around, hand::keys, true};
    auto burst{[&]{
      player.go(post, 5 * metre);
      flight.press(game::action::plant_charge);
      player.wait(0.1);
      flight.press(game::action::arm_charges);
      player.wait(1);
    }};
    flight.relocate(mission(mall, started));
    player.go(present.position, 0, [&]{return world::presents_left(flight.world()) == 0;});
    if(started == errand::lost_presents) {
      burst();
      require(world::errand_done(flight.world(), errand::parked_saucer) && flight.on_errand() == errand::lost_presents && guide_words(flight) == "TAKE THEM TO THE TREE",
              "bursting the saucer puts an end to Lost Presents");
    } else {
      player.go(tree, 0, [&]{return world::errand_done(flight.world(), errand::lost_presents);});
      player.wait(0.1);
      require(flight.on_errand() == errand::parked_saucer && guide_words(flight) == "FIND THE SAUCER" && flight.supply().charge_available, "bringing the presents back puts an end to Parked Saucer");
    }
    require(flight.world().saucers == saucer_posts::undisturbed && flight.statistics().objectives_completed == 1, "the saucers may wake with a mission on foot to do");
    if(started == errand::lost_presents) player.go(tree, 0, [&]{return flight.on_errand() == errand::none;});
    else burst();
    require(world::errands_left(flight.world()) == 0 && flight.on_errand() == errand::none && flight.world().saucers == saucer_posts::asleep && flight.statistics().objectives_completed == 2
      && flight.results().has(game::sortie_status::home), "the two missions aren't both won");
  }
  {
    // However slow, it is won, with nothing for the time it took.
    game::session flight{geometry, mall};
    walker player{flight, around, hand::keys, true};
    flight.relocate(mission(mall, errand::lost_presents));
    while(player.walked < 601) player.step({}, true);
    player.go(present.position, 0, [&]{return world::presents_left(flight.world()) == 0;});
    player.go(tree, 0, [&]{return flight.on_errand() == errand::none;});
    require(flight.statistics().objectives_completed == 1 && flight.statistics().quick_points == 0, "a slow win doesn't count, or scores as a quick one does");
  }
  // Met by chance with the saucers awake, either sends them back to sleep as the briefing's start does.
  mall.set_saucers(saucer_posts::awake, mall.grounds);
  for(auto const met : {errand::lost_presents, errand::parked_saucer}) {
    auto const place{met == errand::lost_presents ? present.position : post};
    auto world{walked_into(mall, {place.x - static_cast<int32_t>(5 * metre), place.y, 720})};
    if(met == errand::parked_saucer) {
      world.objects.push_back(*std::ranges::find(mall.objects, object_type::aircraft, &world::placed_object::type));
      world.objects.back().position = {world.start.x + 6'000, world.start.y, world.objects.back().position.z};
    }
    game::session flight{geometry, world};
    flight.set_invincible(true);                                               // For until then they attack.
    walker player{flight, around};
    require(flight.world().saucers == saucer_posts::awake && flight.on_errand() == errand::none, "a visit begins on a mission");
    if(met == errand::lost_presents) {
      player.go(place, 0, [&]{return world::presents_left(flight.world()) == 0;});
      require(flight.on_errand() == met && flight.world().saucers == saucer_posts::undisturbed && guide_words(flight) == "TAKE THEM TO THE TREE", "a present found by chance leaves the saucers flying");
    } else {
      // with the charge that whoever leaves an aircraft has, planted and set off at once
      player.go(world.objects.back().position, 0, [&]{return flight.player() == game::player_mode::in_aircraft;});
      flight.press(game::action::eject);
      player.wait(0.5);
      require(flight.player() == game::player_mode::on_foot && flight.supply().charge_available, "a pilot who steps out has no charge");
      flight.press(game::action::plant_charge);
      flight.press(game::action::arm_charges);
      player.wait(1);
      require(player.told(radio_notice::saucer_burst) && flight.on_errand() == errand::none && flight.world().saucers == saucer_posts::asleep && flight.results().has(game::sortie_status::home),
              "a saucer burst by chance leaves the others flying");
      require(std::ranges::none_of(flight.snapshot().objects, [](auto const &object){return object.type == object_type::crater || object.type == object_type::shard || object.type == object_type::shard_2;}),
              "what a charge set off at once left is in the saved world for good");
    }
  }
}

// How many craters and how many shards lie about in a world.
std::pair<size_t, size_t> debris(world::theatre const &theatre) {
  auto const count{[&](auto const &...types){
    return static_cast<size_t>(std::ranges::count_if(theatre.objects, [&](auto const &object){return object.has(world::object_flag::present) && ((object.type == types) || ...);}));
  }};
  return {count(object_type::crater), count(object_type::shard, object_type::shard_2)};
}

void debris_checks(resources::geometry_bank const &geometry) {
  // What is bombed and shot from an aircraft is saved as it lies, whether a mission on foot was begun before, comes after or
  // starts with a bomb in the air.
  auto const mall{world::load_theatre(mall_name)};
  ways const around{mall};
  auto const plane{*std::ranges::find(mall.objects, object_type::aircraft, &world::placed_object::type)};
  auto const tower{*std::ranges::find(mall.objects, object_type::control_tower, &world::placed_object::type)};
  auto const raid{[&](game::session &flight){
    // at the control tower from its west, shooting, with a bomb on the way
    auto start{mall.missions.front()};
    start.position = {tower.position.x - 60'000, tower.position.y, 8'000};
    start.heading = 0;
    flight.relocate(start);
    flight.press(game::action::drop_bomb);
    for(double time{0}; time < 8; time += frame) flight.advance_time(nose_at(flight, tower.position, true), frame);
    auto const left{debris(flight.world())};
    require(left.first != 0 && left.second != 0, "a raid leaves no crater, or no pieces: " + std::to_string(left.first) + ", " + std::to_string(left.second));
    require(debris(flight.snapshot()) == left, "what a raid left isn't saved");
    return left;
  }};
  {
    game::session flight{geometry, mall, true};
    flight.set_invincible(true);
    auto const left{raid(flight)};
    flight.relocate(mission(mall, errand::parked_saucer));
    require(flight.on_errand() == errand::parked_saucer && debris(flight.snapshot()) == left, "a mission on foot keeps what a raid before it left from being saved");
    // with what its own charge leaves beside that, and then the next flight of the saved mall
    flight.press(game::action::plant_charge);
    flight.press(game::action::arm_charges);
    for(double time{0}; time < 2; time += frame) flight.advance_time({}, frame);
    require(debris(flight.world()).first == left.first + 1 && debris(flight.snapshot()) == left, "a raid and a mission's charge in one flight aren't told apart");
    require(debris(game::session{geometry, flight.snapshot(), true}.snapshot()) == left, "what a raid left is lost on the next flight");
  }
  {
    // a bomb still falling as the mission starts
    game::session flight{geometry, mall, true};
    flight.set_invincible(true);
    auto start{mall.missions.front()};
    start.position = {tower.position.x - 60'000, tower.position.y, 8'000};
    start.heading = 0;
    flight.relocate(start);
    flight.press(game::action::drop_bomb);
    for(double time{0}; time < 0.2; time += frame) flight.advance_time({}, frame);
    require(debris(flight.world()).first == 0, "a bomb is down at once");
    flight.relocate(mission(mall, errand::lost_presents));
    for(double time{0}; time < 6; time += frame) flight.advance_time({}, frame);
    auto const left{debris(flight.world())};
    require(flight.on_errand() == errand::lost_presents && left.first == 1 && debris(flight.snapshot()) == left, "the crater of a bomb dropped before a mission on foot isn't saved");
  }
  auto const present{things(mall, errand::lost_presents).front().position};
  auto world{walked_into(mall, {present.x - static_cast<int32_t>(5 * metre), present.y, 720})};
  world.objects.push_back(tower);
  world.objects.push_back(plane);
  maths::world_position const boarded{present.x + 6'000, present.y, plane.position.z};
  world.objects.back().position = boarded;
  game::session flight{geometry, world};
  flight.set_invincible(true);
  walker player{flight, around};
  auto const all{world::presents_left(flight.world())};
  player.go(present, 0, [&]{return world::presents_left(flight.world()) < all;});
  require(flight.on_errand() == errand::lost_presents, "a present found doesn't begin its mission");
  player.go(boarded, 0, [&]{return flight.player() == game::player_mode::in_aircraft;});
  player.wait(0.1);
  require(flight.on_errand() == errand::none, "a mission on foot goes on in an aircraft");
  raid(flight);
}

void overlap_checks(resources::geometry_bank const &geometry, bool const near_saucer, bool const every) {
  // What a charge leaves, whichever way it overlaps with the missions: with a present found (f), "Start there" (s) or an
  // aircraft boarded and left (b) before it is planted, between that and its going off, and after; at once or later; at a
  // walk and with FAST; far from the parked saucer and beside it. One rule says what is saved: nothing of a charge planted
  // on a mission, and everything of any other. Planting beside the saucer begins its mission. All 216 orders take long in
  // Debug, so unless every one is wanted, each pairing of what comes before with what comes between is tried once, with the
  // rest in turn.
  auto const mall{world::load_theatre(mall_name)};
  auto const start{mission(mall, errand::parked_saucer)};
  require(start.position == mission(mall, errand::lost_presents).position, "the missions don't start at one place");
  std::array<vec2<int>, 3> constexpr places{{{4, 0}, {5, -6}, {-6, -6}}};       // In metres from there, in the open.
  unsigned int pairing{0};
  unsigned int kept{0};
  unsigned int dropped{0};
  unsigned int bare{0};
  unsigned int pieces_kept{0};
  unsigned int pieces_dropped{0};
  // the player's aircraft and three of the presents are about the missions' start; a blast that reaches all over the mall
  // puts the whole of it beside the saucer
  auto world{walked_into(mall, {start.position.x, start.position.y + 6'000, 720})};
  std::vector<maths::world_position> presents;
  for(auto &object : world.objects) {
    if(world::errand_of(world, object) == errand::lost_presents && presents.size() != places.size()) {
      auto const &place{places[presents.size()]};
      object.position = {start.position.x + static_cast<int32_t>(place.x * metre), start.position.y + static_cast<int32_t>(place.y * metre), object.position.z};
      presents.push_back(object.position);
    }
  }
  if(near_saucer) {
    auto wide{world.errands};
    wide.blast_reach = 1'000'000'000;
    world.set_errands(wide);
  }
  ways const around{world};
  for(std::string_view const before : {"", "f", "s", "fs", "fb", "sb"}) {
    ++pairing;                                                               // So that a row doesn't repeat the one before.
    for(std::string_view const between : {"at once", "", "f", "b", "fb", "bf"}) {
      ++pairing;
      for(std::string_view const after : {"", "f", "s"}) {
        for(bool const fast : {false, true}) {
          unsigned int const turn{pairing % 6};
          if(!every && (after != std::array<std::string_view, 3>{"", "f", "s"}[turn / 2] || fast != (turn % 2 != 0))) continue;
          std::string const order{std::format("{}, planted, {}, set off, {}{}{}", before, between, after, fast ? ", FAST" : "", near_saucer ? ", by the saucer" : "")};
          game::session flight{geometry, world, true};
          walker player{flight, around, hand::keys, fast};
          bool on{false};                                                    // on a mission, by the rule
          size_t found{0};
          auto const leave{[&]{
            flight.press(game::action::eject);
            player.wait(0.5);
            require(flight.player() == game::player_mode::on_foot && flight.supply().charge_available, "a pilot who steps out has no charge: " + order);
          }};
          auto const happen{[&](std::string_view const events){
            for(char const event : events) {
              if(event == 'f') {
                player.go(presents.at(found++), 0, [&]{return world::presents_left(flight.world()) == 8 - found;});
                on = true;
              } else if(event == 's') {
                flight.relocate(start);
                on = on || !world::errand_done(flight.world(), errand::parked_saucer);
              } else {
                // off a little way first, as nobody climbs back in until they have been
                player.go({start.position.x, start.position.y - static_cast<int32_t>(5 * metre), 0}, metre);
                auto const &aircraft{flight.craft()};
                player.go(maths::world_position{aircraft.position}, 0, [&]{return flight.player() == game::player_mode::in_aircraft;});
                player.wait(0.1);
                require(flight.on_errand() == errand::none, "a mission on foot goes on in an aircraft: " + order);
                on = false;
                leave();
              }
            }
            player.wait(0.1);
          }};
          leave();
          happen(before);
          require((flight.on_errand() != errand::none) == on, "a mission on foot is on, or isn't, as it shouldn't be: " + order);
          flight.press(game::action::plant_charge);
          bool const of_mission{on || near_saucer};
          require((flight.on_errand() != errand::none) == of_mission, "planting a charge begins a mission far from the saucer, or doesn't beside it: " + order);
          if(between != "at once") happen(between);
          require(debris(flight.world()) == std::pair<size_t, size_t>{}, "something lies about before the charge goes off: " + order);
          flight.press(game::action::arm_charges);
          player.wait(1.5);
          auto const left{debris(flight.world())};
          // one that touches the player's own aircraft goes off without a crater, as in the original
          require(left.first <= 1 && world::errand_done(flight.world(), errand::parked_saucer) == near_saucer, "a charge leaves no crater, or the saucer bursts far from it, or not beside it: " + order);
          on = flight.on_errand() != errand::none;
          happen(after);
          // a mission's crater may have snowed over by now
          require(of_mission || debris(flight.world()) == left, "what a charge left doesn't lie there: " + order);
          require(debris(flight.snapshot()) == (of_mission ? std::pair<size_t, size_t>{} : left), (of_mission ? "what a mission's charge left is saved: " : "what another charge left isn't saved: ") + order);
          if(left.first != 0) ++(of_mission ? dropped : kept);
          else ++bare;
          if(left.second != 0) ++(of_mission ? pieces_dropped : pieces_kept);
        }
      }
    }
  }
  require((kept != 0 && pieces_kept != 0) != near_saucer && dropped != 0 && bare != 0 && pieces_dropped != 0,
          std::format("too few charges are tried: {} craters kept and {} dropped, {} without one, and pieces of {} kept and of {} dropped", kept, dropped, bare, pieces_kept, pieces_dropped));
}

// A win after this many seconds scores a point more for every four it is short of ten minutes.
void quick_win(game::sortie_statistics const &result, double const took) {
  auto slow{result};
  slow.quick_points = 0;
  require(std::abs(result.quick_points - (600 - took) / 4) < 1.5 && game::calculate_score(result) > game::calculate_score(slow), "a quick win doesn't score as it should: " + std::to_string(result.quick_points));
}

// Walks from a mission's start to each present in turn, as the guide says, and back to the tree.
double play_presents(resources::geometry_bank const &geometry, ways const &around, hand const turns, bool const fast) {
  auto const mall{world::load_theatre(mall_name)};
  game::session flight{geometry, mall};
  walker player{flight, around, turns, fast};
  flight.relocate(mission(mall, errand::lost_presents));
  player.wait(0.5);
  require(player.told(radio_notice::lost_presents) && !player.told(radio_notice::presents_home), "the player isn't told of the presents");
  double const began{player.walked};
  for(unsigned int left{8}; left != 0; --left) {
    auto const camera{flight.render_camera()};
    require(camera.guide && camera.guide->words == "PRESENTS LEFT: " + std::to_string(left) && camera.guide->towards, "the screen doesn't say how many presents are left");
    auto const nearest{world::nearest_present(flight.world(), flight.pilot().position)};
    auto const place{flight.world().objects[*nearest].position};
    // the arrow's bearing and its steps lead to the nearest
    double const heading{maths::word(camera.attitude.heading) * std::numbers::pi / 32'768 + camera.guide->towards->bearing};
    double const away{camera.guide->towards->steps * 1'200.0};
    require(std::hypot(flight.pilot().position.x + std::cos(heading) * away - place.x, flight.pilot().position.y + std::sin(heading) * away - place.y) < 2'000, "the arrow points elsewhere");
    player.go(place, 0, [&]{return world::presents_left(flight.world()) < left;});
    require(world::presents_left(flight.world()) == left - 1, "a present walked up to isn't picked up alone");
    require(flight.statistics().objectives_completed == 0, "the presents are home before they are");
  }
  require(guide_words(flight) == "TAKE THEM TO THE TREE", "the screen doesn't say to go back to the tree");
  player.go({mall.errands.tree.x, mall.errands.tree.y, 0}, 0, [&]{return flight.on_errand() == errand::none;});
  player.wait(0.1);
  double const took{player.walked - began};
  auto const result{flight.results()};
  require(player.told(radio_notice::presents_home) && result.objectives_completed == 1 && guide_words(flight).empty(), "bringing the presents back doesn't win");
  require(result.has(game::sortie_status::home), "a winner isn't as safe as at home");
  quick_win(result, took);
  auto const saved{flight.snapshot()};
  require(world::errand_done(saved, errand::lost_presents) && !world::errand_done(saved, errand::parked_saucer) && saucers(saved).size() == 5 && saved.saucers == saucer_posts::asleep,
          "a won flight doesn't save what it won");
  return took;
}
void presents_checks(resources::geometry_bank const &geometry) {
  auto const mall{world::load_theatre(mall_name)};
  ways const around{mall};
  double const keys{play_presents(geometry, around, hand::keys, false)};
  double const drag{play_presents(geometry, around, hand::drag, false)};
  for(double const took : {keys, drag}) require(took > 180 && took < 360, "Lost Presents takes " + std::to_string(took) + " seconds to walk");
  std::cout << "Lost Presents: " << keys << " s with keys, " << drag << " s with a finger" << std::endl;
}
void fast_checks(resources::geometry_bank const &geometry) {
  auto const mall{world::load_theatre(mall_name)};
  ways const around{mall};
  play_presents(geometry, around, hand::keys, true);
  // Straight through each present with time passing fast, at the longest frames there are too, from every side and off its middle.
  for(auto const &present : things(mall, errand::lost_presents)) {
    unsigned int crossed{0};
    for(double const interval : {1.0 / 120, 1.0 / 60, 0.1}) {
      for(unsigned int side{0}; side != 4; ++side) {
        for(int32_t const aside : {0, 1'900}) {
          game::session flight{geometry, mall};
          auto start{mission(mall, errand::lost_presents)};
          vec2<int32_t> const ahead{side == 0 ? 1 : side == 2 ? -1 : 0, side == 1 ? 1 : side == 3 ? -1 : 0};
          start.position = {present.position.x - ahead.x * 6'000 - ahead.y * aside, present.position.y - ahead.y * 6'000 - ahead.x * aside, 720};
          start.heading = static_cast<maths::angle>(side * 16'384);
          if(!around.clear(start.position, {start.position.x + ahead.x * 9'000, start.position.y + ahead.y * 9'000, 720})) continue;
          ++crossed;
          flight.relocate(start);
          game::input_state input;
          input.walk_forward = true;
          double clock{0};
          bool taken{false};
          for(unsigned int n{0}; !taken && n != static_cast<unsigned int>(2.0 / interval); ++n) {
            flight.update_frame(clock += interval, input, true);
            taken = !std::ranges::contains(things(flight.world(), errand::lost_presents), present.position, &world::placed_object::position);
          }
          require(taken, "a walker goes through a present at fast forward");
        }
      }
    }
    require(crossed >= 6, "a present has nowhere to run past it");
  }
}
void unfinished_checks(resources::geometry_bank const &geometry) {
  auto const mall{world::load_theatre(mall_name)};
  ways const around{mall};
  {
    // Found without the briefing's start: the first present picked up begins the mission, and says so. Left unfinished, it is not won.
    auto const first{things(mall, errand::lost_presents).front().position};
    game::session flight{geometry, walked_into(mall, {first.x, first.y + 8'000, 720})};
    walker player{flight, around};
    require(flight.on_errand() == errand::none && guide_words(flight).empty(), "a visit begins on a mission");
    player.go(things(mall, errand::lost_presents).front().position, 0, [&]{return world::presents_left(flight.world()) < 8;});
    player.wait(0.1);
    require(player.told(radio_notice::lost_presents) && guide_words(flight) == "PRESENTS LEFT: 7", "a present found by chance doesn't begin its mission");
    // the presents already found are out again if the briefing's start is taken after all
    auto const unfinished{flight.snapshot()};
    require(things(unfinished, errand::lost_presents).size() == 7 && !world::errand_done(unfinished, errand::lost_presents) && flight.results().objectives_completed == 0
      && !flight.results().has(game::sortie_status::home), "an unfinished mission counts");
    flight.relocate(mission(mall, errand::lost_presents));
    require(world::presents_left(flight.world()) == 8, "a mission begun again isn't whole");
    // at the tree with presents still out there, nothing is won
    player.go({mall.errands.tree.x, mall.errands.tree.y, 0}, 0, [&]{return world::at_tree(flight.world(), flight.pilot().position);});
    player.wait(1);
    require(flight.statistics().objectives_completed == 0 && flight.on_errand() == errand::lost_presents, "the tree alone wins");
  }
  {
    // however slow, it is won, and a quicker time only scores more
    game::sortie_statistics won;
    won.objectives_completed = 1;
    won.mark(game::sortie_status::home);
    auto quick{won};
    quick.quick_points = 81;
    require(game::calculate_score(won) > 0 && game::calculate_score(quick) > game::calculate_score(won), "a quick time doesn't score more");
    require(quick.encode() == won.encode(), "a quick time is in the original's record");
  }
}

// To the saucer, and the charge planted by it; then clear of it and set off.
double play_saucer(resources::geometry_bank const &geometry, ways const &around, hand const turns, bool const fast) {
  auto const mall{world::load_theatre(mall_name)};
  game::session flight{geometry, mall};
  walker player{flight, around, turns, fast};
  flight.relocate(mission(mall, errand::parked_saucer));
  player.wait(0.5);
  require(player.told(radio_notice::parked_saucer) && guide_words(flight) == "FIND THE SAUCER", "the player isn't told of the saucer");
  double const began{player.walked};
  auto const post{things(mall, errand::parked_saucer).front().position};
  // in the wrong place first: it says so, and there is another
  flight.press(game::action::plant_charge);
  player.wait(0.1);
  require(!flight.supply().charge_available && guide_words(flight) == "TOO FAR OFF: SET IT OFF", "a charge planted far off is taken for one by the saucer");
  flight.press(game::action::arm_charges);
  player.wait(1.5);
  require(flight.supply().charge_available && guide_words(flight) == "FIND THE SAUCER" && world::parked_saucer(flight.world()), "a charge set off in the wrong place isn't replaced");
  player.go(post, 5 * metre);
  require(guide_words(flight) == "PLANT YOUR CHARGE", "the screen doesn't say to plant the charge");
  flight.press(game::action::plant_charge);
  player.wait(0.1);
  require(guide_words(flight) == "GET CLEAR", "the screen doesn't say to get clear");
  auto const from{flight.pilot().position};
  player.go({post.x - static_cast<int32_t>(22 * metre), post.y + static_cast<int32_t>(6 * metre), 0}, 2 * metre);
  require(distance(from, flight.pilot().position) > 15 * metre && guide_words(flight) == "SET IT OFF", "the screen doesn't say to set the charge off");
  auto const asleep{saucers(flight.world())};
  flight.press(game::action::arm_charges);
  auto const burst{flight.sounds().explosions};
  player.wait(1.5);
  require(flight.sounds().explosions > burst && !world::parked_saucer(flight.world()), "the saucer doesn't burst");
  double const took{player.walked - began};
  player.wait(8);                                                              // What falls of it hurts nobody, and wakes nobody.
  auto const result{flight.results()};
  require(player.told(radio_notice::saucer_burst) && result.objectives_completed == 1 && result.has(game::sortie_status::home), "bursting the saucer doesn't win");
  quick_win(result, took);
  require(flight.world().saucers == saucer_posts::asleep && saucers(flight.world()).size() == 5, "the blast wakes the saucers");
  for(size_t n{0}; n != 5; ++n) require(saucers(flight.world())[n].position == asleep[n].position && saucers(flight.world())[n].health == asleep[n].health, "the blast hurts a saucer");
  require(flight.statistics().friendly_destroyed == 0 && !flight.finished() && world::presents_left(flight.world()) == 8, "the blast does harm");
  auto const saved{flight.snapshot()};
  require(world::errand_done(saved, errand::parked_saucer) && !world::errand_done(saved, errand::lost_presents) && things(saved, errand::parked_saucer).empty(), "a won flight doesn't save what it won");
  require(saved.objects.size() == mall.objects.size() - 1, "what the blasts left is in the saved world for good");
  return took;
}
void saucer_checks(resources::geometry_bank const &geometry) {
  auto const mall{world::load_theatre(mall_name)};
  ways const around{mall};
  double const keys{play_saucer(geometry, around, hand::keys, false)};
  double const drag{play_saucer(geometry, around, hand::drag, false)};
  play_saucer(geometry, around, hand::keys, true);
  for(double const took : {keys, drag}) require(took > 180 && took < 360, "Parked Saucer takes " + std::to_string(took) + " seconds to walk");
  std::cout << "Parked Saucer: " << keys << " s with keys, " << drag << " s with a finger" << std::endl;
  {
    // A charge nobody sets off is replaced too, once its time has run out; and one left there isn't the saucer's end.
    game::session flight{geometry, mall};
    walker player{flight, around};
    flight.relocate(mission(mall, errand::parked_saucer));
    player.wait(0.1);
    flight.press(game::action::plant_charge);
    for(double time{0}; time < 13; time += frame) player.step({}, true);
    require(flight.supply().charge_available && world::parked_saucer(flight.world()) && flight.statistics().objectives_completed == 0, "a charge that is never set off isn't replaced");
    require(!world::errand_done(flight.snapshot(), errand::parked_saucer), "an unfinished mission counts");
  }
  {
    // Off this mission there is only the one charge.
    game::session flight{geometry, mall, true};
    flight.press(game::action::eject);
    flight.advance_time({}, frame);
    require(flight.supply().charge_available, "a walking pilot has no charge");
    flight.press(game::action::plant_charge);
    flight.press(game::action::arm_charges);
    for(unsigned int n{0}; n != 300; ++n) flight.advance_time({}, frame);
    require(!flight.supply().charge_available && flight.on_errand() == errand::none, "every walker has as many charges as they like");
  }
  // Nothing but a planted charge bursts it: not a round, a bomb or an aircraft.
  auto world{mall};
  game::combat weapons{geometry, world};
  auto const index{*world::parked_saucer(world)};
  for(auto const type : {object_type::bullets, object_type::missile, object_type::aircraft, object_type::bomb}) {
    world::placed_object attacker;
    attacker.position = world.objects[index].position;
    attacker.type = type;
    attacker.flags = 0xff;
    for(unsigned int n{0}; n != 80; ++n) weapons.damage(index, attacker, type == object_type::aircraft);
  }
  require(world::parked_saucer(world) == index && world.saucers == saucer_posts::asleep, "the parked saucer is shot to pieces");
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) try {
  std::filesystem::path const directory{argc > 1 ? argv[1] : ""};
  if(directory.filename() != "errands-checks") throw std::invalid_argument{"errands_checks needs its own directory, errands-checks"};
  std::string_view const part{argc > 2 ? argv[2] : ""};
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  bool const all{part.empty()};
  if(all || part == "rules") {
    place_checks();
    rule_checks();
    career_checks(directory / part);
  }
  if(all || part == "starts") {
    start_checks(geometry);
    briefing_checks(directory / part);
    fight_checks(geometry);
    debris_checks(geometry);
    unfinished_checks(geometry);
  }
  if(part == "overlaps") {
    for(bool const near_saucer : {false, true}) overlap_checks(geometry, near_saucer, true);
  }
  if(all || part == "overlaps_away") overlap_checks(geometry, false, false);
  if(all || part == "overlaps_beside") overlap_checks(geometry, true, false);
  if(all || part == "presents") presents_checks(geometry);
  if(all || part == "fast") fast_checks(geometry);
  if(all || part == "saucer") saucer_checks(geometry);
  if(all || part == "together") together_checks(geometry);
  std::cout << "The mall's missions on foot start, are won and are kept as they should be" << std::endl;
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
