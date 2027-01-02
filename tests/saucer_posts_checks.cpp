// The mall's mission: its saucers doze at their posts until one is hit, then fly over the mall alone, one shot down bursts in the air, a saved mall puts
// those left back at their posts, and every other world keeps the original's saucers.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "game/actors.h"
#include "game/campaign.h"
#include "game/session.h"
#include "game/timing.h"
#include "maths/integer.h"
#include "platform/storage.h"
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
using world::object_type;
using world::saucer_posts;

std::string_view constexpr mall_name{"other_worlds/snowmall"};
double constexpr frame{1.0 / 60};

void require(bool const value, std::string const &message) {
  if(!value) throw std::runtime_error{message};
}

bool is_saucer(world::placed_object const &object) {
  return object.type == object_type::objective_saucer && object.has(world::object_flag::present);
}
std::vector<world::placed_object> saucers(world::theatre const &theatre) {
  std::vector<world::placed_object> result;
  std::ranges::copy_if(theatre.objects, std::back_inserter(result), is_saucer);
  return result;
}
unsigned int saucer_at(world::theatre const &theatre, unsigned int number) {
  /// The slot of the theatre's saucer of this number, counted from 0
  for(unsigned int index{0}; index != theatre.objects.size(); ++index) {
    if(is_saucer(theatre.objects[index]) && number-- == 0) return index;
  }
  throw std::runtime_error{"a saucer is missing"};
}
bool same(world::placed_object const &a, world::placed_object const &b) {
  /// As a saved world holds them
  world::theatre one, other;
  one.objects = {a};
  other.objects = {b};
  return world::encode_theatre(one) == world::encode_theatre(other);
}
bool same(std::vector<world::placed_object> const &a, std::vector<world::placed_object> const &b) {
  return std::ranges::equal(a, b, [](auto const &one, auto const &other){return same(one, other);});
}

world::placed_object const bullet{.position{0, 0, 0}, .attitude{}, .type{object_type::bullets}, .flags{0x9}};

void setting_checks(resources::geometry_bank const &geometry) {
  // The mall alone has the setting, and a flight's snapshot keeps it.
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      auto const expected{definition.name == mall_name ? saucer_posts::asleep : saucer_posts::none};
      auto const loaded{world::load_theatre(definition.name)};
      require(loaded.saucers == expected && world::saucers_of(definition.name) == expected, "a world has another's saucers: " + std::string{definition.name});
      auto const flown{game::session(geometry, loaded).snapshot()};
      require(flown.saucers == expected, "a flight's snapshot loses the setting: " + std::string{definition.name});
      require(loaded.grounds.spacing == (expected == saucer_posts::none ? 0 : 150'000) && flown.grounds.middle == loaded.grounds.middle
        && flown.grounds.low == loaded.grounds.low && flown.grounds.high == loaded.grounds.high && flown.grounds.spacing == loaded.grounds.spacing,
        "a world, or a flight's snapshot, has another's grounds: " + std::string{definition.name});
    }
  }
}

void grounds_checks() {
  // Woken, they circle the tree, within the mall; asleep, or in any other world, the airfield, and nowhere is past any edge.
  auto mall{world::load_theatre(mall_name)};
  auto const &[middle, low, high, spacing]{mall.grounds};
  auto const &scenery{*mall.scenery};
  require(std::ranges::any_of(scenery.pieces, [&](auto const &piece){
    return scenery.models[piece.model].name == "tree_tiers" && piece.position.x == middle.x && piece.position.y == middle.y;
  }), "the saucers' middle isn't the tree");
  require(low.x < middle.x && middle.x < high.x && low.y < middle.y && middle.y < high.y && spacing > 0, "the saucers' middle is past their edges");
  // The edges are the mall's own, but for the north's, which keeps off the runway: every building is within the others, and
  // comes near them.
  auto west{middle.x};
  auto east{middle.x};
  auto south{middle.y};
  for(auto const &building : scenery.screens) {
    west = std::min(west, building.low.x);
    east = std::max(east, building.high.x);
    south = std::min(south, building.low.y);
  }
  require(low.x <= west && west - low.x < 100'000 && high.x >= east && high.x - east < 100'000 && low.y <= south && south - low.y < 100'000,
          "the saucers' edges aren't the mall's");
  auto const runway{std::ranges::find(mall.objects, object_type::runway_piece, &world::placed_object::type)};
  require(runway != mall.objects.end() && runway->position.y - high.y == 160'000, "the saucers' northern edge isn't 1,600 short of the runway");
  int32_t constexpr far{std::numeric_limits<int32_t>::max()};
  struct {
    maths::world_position position;
    bool past;
  } const places[]{
    {{middle.x, middle.y, 0}, false},
    {{low.x, low.y, 0}, false},
    {{high.x, high.y, far}, false},
    {{low.x - 1, middle.y, 0}, true},
    {{high.x + 1, middle.y, 0}, true},
    {{middle.x, low.y - 1, 0}, true},
    {{middle.x, high.y + 1, 0}, true},
    {{-far - 1, -far - 1, 0}, true},
    {{far, far, 0}, true},
    {maths::world_position{mall.start}, true},
  };
  vec2<int32_t> const start{mall.start.x, mall.start.y};
  for(auto const rule : {saucer_posts::none, saucer_posts::asleep, saucer_posts::awake}) {
    mall.set_saucers(rule);
    bool const awake{rule == saucer_posts::awake};
    require(mall.saucers_circle() == (awake ? middle : start), "the saucers circle another place than their world's rule gives");
    for(auto const &[position, past] : places) require(mall.past_saucers(position) == (past && awake), "a place is on the wrong side of the mall's edges");
  }
}

void waking_checks(resources::geometry_bank const &geometry) {
  // The original's rule: asleep only at strength 4 and up, each woken alone once it has lost half its health, and then mended.
  auto const mall{world::load_theatre(mall_name)};
  auto advanced{[&](world::theatre &theatre, game::combat &weapons, unsigned int const steps, uint32_t const seed){
    weapons.random_stream() = maths::random_source{seed};
    game::actors actors{geometry, theatre, weapons};
    maths::fixed_vector const velocity{0, 0, 0};
    for(uint32_t step{0}; step != steps; ++step) actors.advance({theatre.start, theatre.start, velocity, false, step * 40}, {5, 5});
  }};
  struct {
    saucer_posts rule;
    uint16_t strength;
    unsigned int hits;
    std::array<bool, 2> flying;                                                // The one hit, and another.
    uint8_t health;                                                            // Of the one hit.
  } const cases[]{
    {saucer_posts::none, 2, 0, {true, true}, 50},
    {saucer_posts::none, 5, 0, {false, false}, 50},
    {saucer_posts::none, 5, 1, {false, false}, 49},
    {saucer_posts::none, 5, 26, {true, false}, 50},
    {saucer_posts::asleep, 2, 0, {false, false}, 50},
    {saucer_posts::asleep, 5, 0, {false, false}, 50},
    {saucer_posts::asleep, 2, 1, {true, true}, 49},
    {saucer_posts::asleep, 5, 1, {true, true}, 49},
  };
  for(auto const &each : cases) {
    auto theatre{mall};
    theatre.set_saucers(each.rule);
    for(auto &object : theatre.objects) {
      if(is_saucer(object)) object.flags = static_cast<uint16_t>((object.flags & 0x0fffu) | each.strength << 12);
    }
    game::combat weapons{geometry, theatre};
    std::array const slots{saucer_at(theatre, 1), saucer_at(theatre, 3)};
    for(unsigned int hit{0}; hit != each.hits; ++hit) weapons.damage(slots[0], bullet);
    auto const before{theatre.objects};
    advanced(theatre, weapons, 40, 7);
    for(unsigned int const which : {0u, 1u}) {
      auto const &now{theatre.objects[slots[which]]};
      auto const &then{before[slots[which]]};
      bool const moved{now.velocity.x != then.velocity.x || now.velocity.y != then.velocity.y};
      require(moved == each.flying[which] && (now.timer < 32'700) == each.flying[which], "a saucer sleeps or flies against its world's rule");
    }
    require(theatre.objects[slots[0]].health == each.health, "a saucer has another health once hit than its world's rule gives it");
    require(theatre.saucers == (each.rule == saucer_posts::asleep && each.hits != 0 ? saucer_posts::awake : each.rule), "a hit on a saucer sets the wrong rule");
    if(!each.flying[0] && !each.flying[1]) {
      require(weapons.random_stream().seed() == maths::random_source{7}.seed(), "a sleeping saucer draws from the random stream");
    }
  }
  // Over the runway the original's drop bombs and fire shells, and the mall's do neither.
  for(auto const rule : {saucer_posts::none, saucer_posts::awake}) {
    auto theatre{mall};
    theatre.set_saucers(rule);
    for(auto &object : theatre.objects) {
      if(!is_saucer(object)) continue;
      object.position = {theatre.start.x, theatre.start.y, 100'000};
      object.timer = 32'000;
    }
    game::combat weapons{geometry, theatre};
    advanced(theatre, weapons, 2'000, 7);
    for(auto const type : {object_type::bomb, object_type::aa_shell}) {
      auto const fired{std::ranges::count_if(theatre.objects, [&](auto const &object){return object.type == type && object.flags != 0;})};
      require((fired != 0) == (rule == saucer_posts::none), rule == saucer_posts::none ? "the original's saucers drop no bombs or fire no shells" : "the mall's saucers drop bombs or fire shells");
    }
  }
  // Nothing but a hit on a saucer wakes them.
  auto struck{mall};
  game::combat weapons{geometry, struck};
  auto const tower{std::ranges::find(struck.objects, object_type::control_tower, &world::placed_object::type)};
  weapons.damage(static_cast<unsigned int>(tower - struck.objects.begin()), bullet);
  require(struck.saucers == saucer_posts::asleep, "a hit on the tower wakes the saucers");
}

void bursting_checks(resources::geometry_bank const &geometry) {
  // Shot down in the mall, a saucer is gone at once, and counts once; under the original's rule it falls first.
  for(auto const rule : {saucer_posts::none, saucer_posts::asleep, saucer_posts::awake}) {
    for(bool const rammed : {false, true}) {
      auto theatre{world::load_theatre(mall_name)};
      theatre.set_saucers(rule);
      game::combat weapons{geometry, theatre};
      unsigned int const slot{saucer_at(theatre, 0)};
      if(rammed) {
        weapons.damage(slot, bullet, true);
      } else {
        for(unsigned int hit{0}; hit != 49; ++hit) weapons.damage(slot, bullet);
        require(theatre.objects[slot].health == 1 && weapons.stats().objectives_completed == 0, "a saucer is down before its last hit");
        weapons.damage(slot, bullet);
      }
      bool const falls{rule == saucer_posts::none};
      require((theatre.objects[slot].flags != 0) == falls, falls ? "the original's saucer doesn't fall" : "a saucer shot down in the mall doesn't burst");
      auto const explosions{std::ranges::count_if(theatre.objects, [](auto const &object){return object.type == object_type::explosion && object.flags != 0;})};
      require(explosions == 1 && weapons.sounds().explosions == 1, "a saucer doesn't go down with one explosion, heard once");
      for(unsigned int hit{0}; hit != 3; ++hit) weapons.damage(slot, bullet);
      require(weapons.stats().objectives_completed == 1 && weapons.stats().resource_kills == 1, "a saucer shot down doesn't count once");
      if(rule == saucer_posts::asleep) require(theatre.saucers == saucer_posts::awake && saucers(theatre).size() == 4, "ramming a saucer doesn't wake the rest");
    }
  }
}

world::theatre before_the_mission() {
  /// The mall as a career saved it before it had saucers, with an aircraft wrecked in it
  auto old{world::load_theatre(mall_name)};
  std::erase_if(old.objects, [&](auto const &object){return is_saucer(object) || world::errand_of(old, object) != world::errand::none;});
  old.tiles.front().storage_flags = 0;
  auto const parked{std::ranges::find(old.objects, object_type::aircraft, &world::placed_object::type)};
  parked->flags = static_cast<uint16_t>((parked->flags | 0x104u) & ~8u);
  return old;
}

void settling_checks() {
  auto const mall{world::load_theatre(mall_name)};
  auto const posts{saucers(mall)};
  require(posts.size() == 5, "the mall hasn't five saucers");
  auto rest{[](world::theatre theatre){
    std::erase_if(theatre.objects, [](auto const &object){return object.type == object_type::objective_saucer;});
    return theatre.objects;
  }};
  // Whichever are left, wherever they flew and however hurt, as many take the first posts; settled again, nothing changes.
  for(unsigned int down{0}; down != 32; ++down) {
    auto flown{mall};
    flown.set_saucers(saucer_posts::awake, {});
    for(unsigned int number{0}; number != 5; ++number) {
      auto &object{flown.objects[saucer_at(mall, number)]};
      object.position.x += 90'000;
      object.timer = 31'000;
      object.health = 3;
      if((down >> number & 1u) != 0) object.flags = number % 2 == 0 ? uint16_t{0} : static_cast<uint16_t>(object.flags | 0x200u);   // gone, or falling and done with
    }
    flown.empty_slots.assign(2, ~0u);
    auto const others{rest(flown)};
    auto settled{flown};
    world::settle_saucers(settled, mall);
    auto const left{static_cast<size_t>(5 - std::popcount(down))};
    require(same(saucers(settled), {posts.begin(), posts.begin() + static_cast<std::ptrdiff_t>(left)}), "the saucers left aren't at the first posts, asleep and whole");
    require(same(rest(settled), others), "settling the saucers changes another object");
    require(settled.grounds.middle == mall.grounds.middle && settled.grounds.spacing == mall.grounds.spacing, "settled saucers lose their grounds");
    require(settled.saucers == saucer_posts::asleep && settled.next_object(0) == 0, "settled saucers are awake, or lost");
    auto again{settled};
    world::settle_saucers(again, mall);
    require(same(again.objects, settled.objects), "settling the saucers twice changes them");
  }
  // From before the mission: all five, whatever else the world has lost, and only until it has them.
  auto old{before_the_mission()};
  auto const others{old.objects};
  world::settle_saucers(old, mall);
  require(same(saucers(old), posts) && same(rest(old), others), "a mall from before the mission isn't given its five saucers alone");
  std::erase_if(old.objects, is_saucer);
  world::settle_saucers(old, mall);
  require(saucers(old).empty(), "a won mission's saucers come back");
  world::theatre empty;
  world::settle_saucers(empty, mall);
  require(same(empty.objects, posts), "an empty mall isn't given its saucers");
  // more than the world has posts, as no save has
  auto crowded{mall};
  crowded.objects.insert(crowded.objects.end(), posts.begin(), posts.end());
  world::settle_saucers(crowded, mall);
  require(saucers(crowded).size() == 5, "a mall has more saucers than posts");
  // Worlds whose saucers have no posts are left alone, theirs with them.
  for(std::string_view const name : {"other_worlds/flatland", "other_worlds/cobworks", "white_sands"}) {
    auto const original{world::load_theatre(name)};
    auto saved{original};
    saved.tiles.front().storage_flags ^= 0x55;
    for(auto &object : saved.objects) object.position.x += 1;
    saved.empty_slots.assign(1, 5);
    auto const before{world::encode_theatre(saved)};
    world::settle_saucers(saved, original);
    require(world::encode_theatre(saved) == before && saved.empty_slots.size() == 1, "settling changes another world");
  }
}

void career_checks(std::filesystem::path const &directory) {
  std::filesystem::remove_all(directory);
  auto const mall{world::load_theatre(mall_name)};
  auto const posts{saucers(mall)};
  auto const file{directory / "other_worlds" / "THT" / "1.THT"};
  int constexpr on_foot{2};                                                    // The mall's other missions, which these flights leave alone.
  auto open{[&]{
    game::campaign_store campaign{directory};
    campaign.select_campaign(world::campaign_id::other_worlds);
    if(!campaign.pilots().empty()) campaign.activate(0);
    return campaign;
  }};
  auto remaining{[](game::campaign_store const &campaign, std::string_view const name){
    auto const theatres{campaign.theatres()};
    auto const found{std::ranges::find(theatres, name, &game::saved_theatre::definition)};
    require(found != theatres.end(), "a career lost its world: " + std::string{name});
    return static_cast<int>(found->objectives_remaining);
  }};
  game::sortie_statistics visit;
  visit.mark(game::sortie_status::home);
  visit.mark(game::sortie_status::landed);
  visit.kla_kills[1] = 3;
  auto const old{before_the_mission()};
  {
    auto campaign{open()};
    campaign.create_pilot("Shopper");
    campaign.finish_sortie(mall_name, old, visit);
  }
  auto const saved{corncob::platform::read_binary(file)};
  auto const score{open().active_pilot()->career_score()};
  require(score != 0, "the old career has no score to keep");
  {
    // The menus tell of the five, and of the two missions on foot, without a change to the file; loaded, the world has them and all it had.
    auto campaign{open()};
    require(remaining(campaign, mall_name) == 5 + on_foot, "the menus don't offer an old mall career the mission");
    require(corncob::platform::read_binary(file) == saved, "opening a menu changes a saved world");
    auto loaded{campaign.load_world(mall_name)};
    require(loaded && same(saucers(*loaded), posts), "an old mall career isn't given the saucers");
    auto others{loaded->objects};
    std::erase_if(others, [&](auto const &object){return is_saucer(object) || world::errand_of(*loaded, object) != world::errand::none;});
    require(same(others, old.objects), "an old mall career loses what it had");
    // two shot down, one of the rest hurt and away from its post
    unsigned int const slots[]{saucer_at(*loaded, 0), saucer_at(*loaded, 1), saucer_at(*loaded, 4)};
    loaded->objects[slots[0]].flags = loaded->objects[slots[1]].flags = 0;
    loaded->objects[slots[2]].position.y += 400'000;
    loaded->objects[slots[2]].health = 9;
    std::erase_if(loaded->objects, [](auto const &object){return object.flags == 0;});
    loaded->set_saucers(saucer_posts::awake);
    auto sortie{visit};
    sortie.objectives_completed = 2;
    campaign.finish_sortie(mall_name, *loaded, sortie);
  }
  {
    auto campaign{open()};
    require(campaign.active_pilot()->career_score() > score, "an old mall career loses its score");
    require(remaining(campaign, mall_name) == 3 + on_foot, "the menus count another number of saucers than are left");
    auto loaded{campaign.load_world(mall_name)};
    require(loaded && same(saucers(*loaded), {posts.begin(), posts.begin() + 3}) && loaded->saucers == saucer_posts::asleep, "the saucers left aren't back at their posts");
    std::erase_if(loaded->objects, is_saucer);
    auto sortie{visit};
    sortie.objectives_completed = 3;
    campaign.finish_sortie(mall_name, *loaded, sortie);
  }
  for(unsigned int flight{0}; flight != 3; ++flight) {
    auto campaign{open()};
    auto const loaded{campaign.load_world(mall_name)};
    require(remaining(campaign, mall_name) == on_foot && loaded && saucers(*loaded).empty(), "a won mission's saucers come back to a career");
    campaign.finish_sortie(mall_name, *loaded, visit);
  }
  {
    // Someone without a career, whose world is kept only in memory, has theirs back too.
    auto campaign{open()};
    campaign.deactivate();
    campaign.open_theatre(mall_name, mall);
    auto flown{mall};
    flown.set_saucers(saucer_posts::awake);
    flown.objects[saucer_at(flown, 0)].flags = 0;
    flown.objects[saucer_at(flown, 1)].position.x += 70'000;
    campaign.finish_sortie(mall_name, flown, visit);
    auto const loaded{campaign.load_world(mall_name)};
    require(loaded && same(saucers(*loaded), {posts.begin(), posts.begin() + 4}) && loaded->saucers == saucer_posts::asleep, "a trainee's saucers aren't back at their posts");
  }
  // Every other world loads from a career byte for byte as it was saved, awake or half shot saucers and all.
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      if(definition.name == mall_name) continue;
      std::filesystem::remove_all(directory);
      game::campaign_store campaign{directory};
      campaign.select_campaign(definition.campaign);
      campaign.create_pilot(definition.dos_name);
      auto flown{world::load_theatre(definition.name)};
      flown.tiles.front().storage_flags ^= 1;
      for(auto &object : flown.objects) {
        if(object.type != object_type::objective_saucer) continue;
        object.timer = 31'000;
        object.health = 7;
        object.position.x += 1'234;
      }
      campaign.finish_sortie(definition.name, flown, visit);
      auto const loaded{campaign.load_world(definition.name)};
      require(loaded && loaded->saucers == saucer_posts::none && world::encode_theatre(*loaded) == world::encode_theatre(flown), "another world loads changed: " + std::string{definition.name});
    }
  }
  std::filesystem::remove_all(directory);
}

double radians(maths::angle const angle) {
  return maths::word(angle) / 32'768.0 * std::numbers::pi;
}

// Flies an aircraft by the player's own controls: turns its nose on the nearest saucer, leading it a little, and shoots once
// it is near and ahead. It dodges nothing. With nothing to chase it flies to and fro over the mall, 600 up.
class pilot {
private:
  static double constexpr gentle{200};                                         // Of the stick's 512.

public:
  static game::input_state fly(game::session const &flight, bool const chasing) {
    auto const &craft{flight.craft()};
    vec3<double> const here{vec3<double>{craft.position} / 100.0};
    double const heading{radians(craft.attitude.heading)};
    double const pitch{radians(craft.attitude.pitch)};
    double const roll{radians(craft.attitude.roll)};
    vec3<double> const ahead{std::cos(heading) * std::cos(pitch), std::sin(heading) * std::cos(pitch), -std::sin(pitch)};
    vec3<double> const level_left{-std::sin(heading), std::cos(heading), 0};
    vec3<double> const level_up{ahead.y * level_left.z - ahead.z * level_left.y, ahead.z * level_left.x - ahead.x * level_left.z, ahead.x * level_left.y - ahead.y * level_left.x};
    auto const left{level_left * std::cos(roll) + level_up * std::sin(roll)};
    auto const up{level_up * std::cos(roll) - level_left * std::sin(roll)};
    auto dot{[](vec3<double> const &a, vec3<double> const &b){return a.x * b.x + a.y * b.y + a.z * b.z;}};
    auto off{[&](vec3<double> const &way){return std::acos(std::clamp(dot(way, ahead) / std::max(1.0, way.length()), -1.0, 1.0));}};
    vec3<double> const onward{std::cos(heading), std::sin(heading), 0};
    auto way{onward};
    double range{0};
    if(!chasing) {
      // straight on, and back once it is far from the mall's middle
      vec3<double> const middle{vec3<double>{9'500, 12'800, here.z} - here};
      if(middle.length() > 4'000) way = middle / middle.length();
      way.z = std::clamp((600 - here.z) / 1'000, -0.3, 0.3);
    } else {
      double best{1e18};
      for(auto const &object : flight.world().objects) {
        if(!is_saucer(object)) continue;
        auto const to{vec3<double>{object.position} / 100.0 - here};
        double const cost{to.length() * 1.5 - dot(to, ahead)};
        if(cost >= best) continue;
        best = cost;
        range = to.length();
        way = to + vec3<double>{object.velocity} / 1'600.0 * (range / 47);
      }
      // too near to turn on: past it first
      if(range < 500 && off(way) > 1) way = onward;
    }
    if(here.z < 330 || here.z + craft.velocity.z * 0.054 < 330) way = onward + vec3<double>{0, 0, 0.35};
    vec3<double> const aim{dot(way, ahead), dot(way, left), dot(way, up)};
    double const turn{off(way)};
    double const lean{std::atan2(aim.y, aim.z)};
    double const weight{std::clamp(turn / 0.15, 0.0, 1.0)};
    auto stick{[](double const value){return static_cast<int16_t>(std::clamp(value, -gentle, gentle));}};
    game::input_state input{};
    input.stick.roll = stick((1 - weight) * -roll * 300 - weight * lean * 500);
    input.stick.pitch = std::cos(lean) > 0.3 || turn < 0.15 ? stick(std::atan2(aim.z, aim.x) * 1'600) : int16_t{0};
    input.stick.rudder = stick(std::atan2(aim.y, aim.x) * 1'500);
    input.throttle_up = craft.throttle < 200;
    if(chasing && range > 0 && range < 1'400 && turn < 0.05) {
      input.weapons.cannon = true;
      input.weapons.missile = range < 900;
    }
    return input;
  }
};

void start_mission(game::session &flight, uint32_t const seed) {
  /// Into the air at the mission's start, as the missions' menu starts it
  flight.random_stream() = maths::random_source{seed};
  for(unsigned int frames{0}; frames != 60 && flight.player() == game::player_mode::on_foot; ++frames) flight.advance({});
  flight.relocate(flight.world().missions.at(0));
  while(flight.take_radio()) {}
}

unsigned int count(game::session const &flight, object_type const type) {
  return static_cast<unsigned int>(std::ranges::count_if(flight.world().objects, [&](auto const &object){return object.type == type && object.has(world::object_flag::present);}));
}

void staying_checks(resources::geometry_bank const &geometry, std::initializer_list<uint32_t> const seeds) {
  // Awake, they fly over the mall for as long as the flight lasts: apart, over the roofs, without a jump, and back once past
  // its edges, which their sway from side to side takes them over by 500 or so.
  for(uint32_t const seed : seeds) {
    auto awake{world::load_theatre(mall_name)};
    auto const grounds{awake.grounds};
    awake.set_saucers(saucer_posts::awake);
    game::session flight{geometry, awake};
    start_mission(flight, seed);
    auto last{saucers(flight.world())};
    unsigned int past{0};
    unsigned int steps{0};
    for(double time{0}; time < 300; time += frame) {
      flight.advance_time(pilot::fly(flight, false), frame);
      auto const now{saucers(flight.world())};
      require(now.size() == 5, "a saucer goes down though nobody shoots at it");
      for(unsigned int number{0}; number != 5; ++number) {
        auto const &at{now[number].position};
        auto const &from{last[number]};
        double const speed{std::max(std::hypot(now[number].velocity.x, now[number].velocity.y), std::hypot(from.velocity.x, from.velocity.y))};
        require(std::hypot(at.x - from.position.x, at.y - from.position.y) < speed * frame / game::timing::seconds_per_step + 10, "a saucer jumps");
        require(std::hypot(now[number].velocity.x - from.velocity.x, now[number].velocity.y - from.velocity.y) < 200, "a saucer turns in a jerk");
        require(at.z >= 45'000, "a saucer comes down among the roofs");
        if(time < 60) continue;                                                // To reach the mall, and one another's distance, from their posts.
        ++steps;
        if(flight.world().past_saucers(at)) ++past;
        require(at.x > grounds.low.x - 80'000 && at.x < grounds.high.x + 80'000 && at.y > grounds.low.y - 80'000 && at.y < grounds.high.y + 80'000,
                "a saucer leaves the mall");
        for(unsigned int other{0}; other != number; ++other) {
          require(std::hypot(at.x - now[other].position.x, at.y - now[other].position.y) > 20'000, "two saucers bunch up");
        }
      }
      last = now;
    }
    require(past * 20 < steps, "the saucers spend their time past the mall's edges");
  }
}

void leaving_checks(resources::geometry_bank const &geometry) {
  // With the saucers awake, whoever waits on the runway and takes off from it isn't shot at, and over the mall is.
  for(uint32_t const seed : {7'919u, 15'838u, 23'757u}) {
    auto awake{world::load_theatre(mall_name)};
    awake.set_saucers(saucer_posts::awake);
    game::session flight{geometry, awake};
    flight.random_stream() = maths::random_source{seed};
    while(flight.player() == game::player_mode::on_foot) flight.advance_time({}, frame);
    bool airborne{false};
    bool shot_at{false};
    for(double time{0}; time < 240 && !shot_at; time += frame) {
      game::input_state input{};
      if(airborne) {
        input = pilot::fly(flight, false);
      } else if(time > 60) {
        input.throttle_up = true;
        input.stick.pitch = flight.craft().velocity.x > 2'200 ? int16_t{150} : int16_t{0};
        airborne = flight.craft().position.z > 25'000;
      }
      bool const outside{flight.world().past_saucers(flight.craft().position)};
      flight.advance_time(input, frame);
      shot_at = count(flight, object_type::kla) != 0;
      require(!shot_at || !outside, "the saucers shoot at someone off the mall");
    }
    require(airborne && shot_at, "the saucers leave someone over the mall alone");
  }
}

void winning_checks(resources::geometry_bank const &geometry) {
  // The mission is won by the player's own controls, and the saucers, awake, fly over the mall and never into it.
  auto const solid{resources::solid_boxes(*world::load_theatre(mall_name).scenery)};
  unsigned int won{0};
  bool shot_back{false};
  // Two flights of sixteen, as how each goes is up to chance, and to each compiler's last digit.
  for(uint32_t seed{7'919}; seed != 17 * 7'919 && won != 2; seed += 7'919) {
    game::session flight{geometry, world::load_theatre(mall_name)};
    start_mission(flight, seed);
    unsigned int woken{0};
    unsigned int news{0};
    for(double time{0}; time < 420 && !flight.finished() && !saucers(flight.world()).empty(); time += frame) {
      flight.advance_time(pilot::fly(flight, true), frame);
      if(auto const notice{flight.take_radio()}) {
        if(*notice == resources::radio_notice::saucers_awake) ++woken;
        if(*notice == resources::radio_notice::objective_complete || *notice == resources::radio_notice::objective_damaged) ++news;
      }
      shot_back = shot_back || count(flight, object_type::kla) != 0;
      require(count(flight, object_type::bomb) + count(flight, object_type::aa_shell) == 0, "a saucer drops a bomb or fires a shell over the mall");
      for(auto const &object : flight.world().objects) {
        if(object.type != object_type::objective_saucer || object.flags == 0) continue;
        require(object.has(world::object_flag::collision_callback), "a saucer falls over the mall");
        require(std::ranges::none_of(solid, [&](resources::solid_box const &box){
          return !box.camera_only && object.position.x > box.low.x && object.position.x < box.high.x && object.position.y > box.low.y
            && object.position.y < box.high.y && object.position.z > box.low.z && object.position.z < box.high.z;
        }), "a saucer flies through a building");
      }
    }
    if(!saucers(flight.world()).empty()) continue;
    ++won;
    require(flight.results().objectives_completed == 5 && flight.results().friendly_destroyed == 0, "a won mission doesn't count its five saucers alone");
    require(woken == 1 && news >= 4, "the flight isn't told once that the saucers wake, and of each shot down");
    require(saucers(flight.snapshot()).empty(), "a won mission leaves saucers in the saved world");
  }
  require(won == 2, "an unhurried pilot doesn't win the mission");
  require(shot_back, "the saucers never fight back");
}

void lasting_checks(resources::geometry_bank const &geometry) {
  // Awake, the saucers don't bring themselves down, even with the player level with one of them: only the player does.
  for(uint32_t const seed : {7'919u, 15'838u, 23'757u}) {
    auto awake{world::load_theatre(mall_name)};
    awake.set_saucers(saucer_posts::awake);
    game::session flight{geometry, awake};
    flight.begin_scripted_flight({836'000, 1'630'000, 70'000}, {}, 5'000, 160, false, seed);
    for(unsigned int step{0}; step != 60 * 60; ++step) {
      if(step % 6 == 0) {
        // back to 1,000 west of the first, and level with it
        auto const &saucer{flight.world().objects[saucer_at(flight.world(), 0)]};
        flight.relocate({.title{"level"}, .position{saucer.position.x - 100'000, saucer.position.y, saucer.position.z}, .heading{0}});
      }
      flight.advance_time({}, frame);
      require(saucers(flight.world()).size() == 5, "a saucer brings itself down");
    }
  }
}

void telling_checks(resources::geometry_bank const &geometry) {
  // A slow frame holds many steps. When a saucer is hit and shot down within one, as in some of these flights, the news is
  // still that the rest are awake.
  auto const mall{world::load_theatre(mall_name)};
  unsigned int together{0};
  for(uint32_t seed{7'919}; seed != 9 * 7'919; seed += 7'919) {
    game::session flight{geometry, mall};
    start_mission(flight, seed);
    std::optional<resources::radio_notice> first;
    for(unsigned int frames{0}; frames != 200 && flight.world().saucers == saucer_posts::asleep; ++frames) {
      for(unsigned int steps{0}; steps != 30; ++steps) flight.advance_time(pilot::fly(flight, true), frame);
      first = flight.take_radio();
    }
    require(first == resources::radio_notice::saucers_awake, "other news hides that the saucers are awake");
    if(flight.statistics().objectives_completed != 0) ++together;
    for(unsigned int steps{0}; steps != 30; ++steps) flight.advance_time({}, frame);
    require(flight.take_radio() != resources::radio_notice::saucers_awake, "the flight is told twice that the saucers are awake");
  }
  require(together != 0, "no saucer is shot down in the frame it is hit in");
}

void losing_checks(resources::geometry_bank const &geometry) {
  // The first hit wakes them all. One who then dives into the car park loses the flight, and the mission is still to be won,
  // on the next, against those left.
  for(uint32_t const seed : {7'919u, 15'838u, 23'757u}) {
    game::session flight{geometry, world::load_theatre(mall_name)};
    start_mission(flight, seed);
    bool told{false};
    for(double time{0}; time < 120 && !flight.finished(); time += frame) {
      auto input{pilot::fly(flight, true)};
      if(flight.world().saucers == saucer_posts::awake) input = {.stick{.pitch{-400}}};
      flight.advance_time(input, frame);
      told = told || flight.take_radio() == resources::radio_notice::saucers_awake;
    }
    auto const left{saucers(flight.world()).size()};
    auto const result{flight.results()};
    require(told && flight.world().saucers == saucer_posts::awake, "a hit doesn't wake the saucers");
    require(result.has(game::sortie_status::killed) && left >= 4 && result.objectives_completed == 5 - left, "a dive into the car park doesn't lose the mission");
    auto next{flight.snapshot()};
    world::settle_saucers(next, world::load_theatre(mall_name));
    require(next.saucers == saucer_posts::asleep && saucers(next).size() == left, "a lost mission can't be flown again against the saucers left");
  }
}

void peace_checks(resources::geometry_bank const &geometry) {
  // Whoever only looks round, on foot or in the air, is left alone, shots at nothing included, and leaves all as it was.
  auto const mall{world::load_theatre(mall_name)};
  auto posts{saucers(mall)};
  for(auto &post : posts) post.health = 50;                                    // as a flight gives them
  for(bool const walking : {true, false}) {
    game::session flight{geometry, mall};
    if(!walking) start_mission(flight, 7);
    auto left_alone{[&]{
      auto const now{saucers(flight.world())};
      require(flight.world().saucers == saucer_posts::asleep && now.size() == 5, "the saucers wake for one who does nothing to them");
      for(unsigned int number{0}; number != 5; ++number) {
        require(now[number].position == posts[number].position && now[number].health == posts[number].health, "a sleeping saucer leaves its post");
      }
      require(count(flight, object_type::kla) + count(flight, object_type::bomb) == 0, "a sleeping saucer attacks");
      require(flight.take_radio() != resources::radio_notice::saucers_awake, "sleeping saucers are said to be awake");
    }};
    if(walking) {
      // An aircraft rolls up and is boarded as a flight begins: out of it again, and away past two of the saucers and back.
      while(flight.player() == game::player_mode::on_foot) flight.advance_time({}, frame);
      flight.press(game::action::eject);
      auto const start{flight.pilot().position};
      for(double time{0}; time < 180; time += frame) {
        flight.advance_time({.walk_forward{time < 95}, .walk_backward{time >= 95}, .accelerated_walking{true}}, frame);
        left_alone();
        require(flight.player() == game::player_mode::on_foot, "the visitor on foot isn't on foot");
        if(time < 95 && time + frame >= 95) require(flight.pilot().position.x - start.x > 500'000, "the visitor on foot doesn't get far");
      }
    } else {
      // round and round over the mall for three minutes, now and then with a burst at the empty sky
      for(double time{0}; time < 180; time += frame) {
        auto input{pilot::fly(flight, false)};
        if(std::fmod(time, 20) < 0.5 && flight.craft().position.z > 70'000) input.weapons.cannon = true;
        flight.advance_time(input, frame);
        left_alone();
      }
    }
    require(!flight.finished() && flight.aircraft_damage().total == 0, "one who only looks round is hurt");
    auto left{saucers(flight.snapshot())};
    for(auto &object : left) object.attitude.heading = 0;                      // Asleep, they turn on the spot.
    require(same(left, posts), "a peaceful visit changes the saucers");
  }
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) try {
  std::filesystem::path const directory{argc > 1 ? argv[1] : ""};
  if(directory.filename() != "saucer-posts-checks") throw std::invalid_argument{"saucer_posts_checks needs its own directory, saucer-posts-checks"};
  std::string_view const part{argc > 2 ? argv[2] : ""};
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  bool const all{part.empty()};
  if(!all && !std::ranges::contains(std::array<std::string_view, 5>{"rules", "visits", "stays", "stays_on", "fights"}, part)) throw std::invalid_argument{"saucer_posts_checks has no such part"};
  if(all || part == "rules") {
    setting_checks(geometry);
    grounds_checks();
    waking_checks(geometry);
    bursting_checks(geometry);
    settling_checks();
    career_checks(directory);
  }
  // The flights, in parts that take about as long as one another.
  if(all || part == "visits") {
    peace_checks(geometry);
    telling_checks(geometry);
    losing_checks(geometry);
  }
  if(all || part == "stays") staying_checks(geometry, {7'919, 15'838});
  if(all || part == "stays_on") staying_checks(geometry, {23'757, 31'676});
  if(all || part == "fights") {
    leaving_checks(geometry);
    winning_checks(geometry);
    lasting_checks(geometry);
  }
  std::cout << "The mall's saucers sleep, wake, burst and come back as they should, and every other world's as the original's" << std::endl;
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
