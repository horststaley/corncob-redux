#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <numeric>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/flight_scene.h"
#include "game/session.h"
#include "graphics/scene.h"
#include "graphics/snowfall.h"
#include "graphics/strollers.h"
#include "maths/random.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "resources/geometry_bank.h"
#include "resources/world_scenery.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

std::string_view constexpr mall_name{"other_worlds/snowmall"};
int32_t constexpr on_foot_height{720};                                            // of a walking pilot's eye over the ground

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

void refused(std::string_view const text, std::string_view const reason) {
  try {
    resources::parse_world_scenery(text);
  } catch(std::invalid_argument const &error) {
    if(!std::string_view{error.what()}.contains(reason)) throw std::runtime_error{std::string{"malformed snow was refused for another reason: "} + error.what()};
    return;
  }
  throw std::runtime_error{std::string{"malformed snow was accepted: "} + std::string{text}};
}

void format_checks() {
  /// The snow and its shelters, which stand where their pieces do and are not solid
  auto const scenery{resources::parse_world_scenery(
    "scenery 1\n"
    "snow 400000\n"
    "model hall\n"
    "shelter  -10 0 100  30 0 100  30 50 80  -10 50 80\n"                      // a model of shelters alone draws nothing
    "place hall 1000 2000 300 0\n"
    "place hall 1000 2000 300 90\n")};
  require(scenery.snow && scenery.snow->top == 400'000 && scenery.snow->shelters.size() == 2, "the snow was misread");
  auto const &shelters{scenery.snow->shelters};
  using corners = std::array<maths::world_position, 4>;
  require(shelters[0].corners == corners{{{980, 2000, 500}, {1060, 2000, 500}, {1060, 2100, 460}, {980, 2100, 460}}}, "a shelter was misplaced");
  require(shelters[1].corners == corners{{{1000, 1980, 500}, {1000, 2060, 500}, {900, 2060, 460}, {900, 1980, 460}}}, "a turned shelter was misplaced");
  require(resources::solid_boxes(scenery).empty(), "a shelter is solid");
  require(!resources::parse_world_scenery("scenery 1\nmodel hall\nshelter 0 0 9 1 0 9 1 1 9 0 1 9\nplace hall 0 0 0 0\n").snow, "a shelter alone brought snow");

  refused("scenery 1\nsnow\n", "scenery line 2: snow takes the height it falls from");
  refused("scenery 1\nsnow 0\n", "a height in world units must be a whole number from 1");
  refused("scenery 1\nsnow 5\nsnow 5\n", "scenery line 3: the snow is set twice");
  std::string const hall{"scenery 1\nmodel hall\nshelter 0 0 9 1 0 9 1 1 9 0 1 9\n"};
  refused("scenery 1\nshelter 0 0 9 1 0 9 1 1 9 0 1 9\n", "a shelter follows the model it belongs to");
  refused("scenery 1\nmodel hall\nshelter 0 0 0 1 1 1\n", "shelter takes the four corners of a roof");
  refused("scenery 1\nmodel hall\nshelter 0 0 9 1 1 9 1 0 9 0 1 9\n", "a shelter's corners go round a convex shape");
  refused("scenery 1\nmodel hall\nshelter 0 0 9 1 0 9 2 0 9 0 1 9\n", "a shelter's corners go round a convex shape");
  refused("scenery 1\nmodel hall\nshelter 0 0 0 0 1 0 0 1 9 0 0 9\n", "a shelter's corners go round a convex shape");
  refused("scenery 1\nmodel hall\nshelter -1000000000 0 9 1000000000 0 9 1000000000 1 9 -1000000000 1 9\n", "a shelter is half the world across at most");
  refused(hall + "place hall 0 0 0 45\n", "a model with boxes or shelters turns by whole quarter turns alone");
  refused(hall + "place hall 2147483647 0 0 0\n", "the model's boxes or shelters reach past the world's ends");
  refused(hall + "model wall\npoint 1  0 0 0\nfar hall 100\n", "a far model has no boxes or shelters");
}

void snowfall_checks() {
  resources::snowfall const open{.top{400'000}, .shelters{}};
  maths::world_position const eye{1'000'000, 1'500'000, 200'000};
  auto const flakes{graphics::falling_snow(open, eye, 10, 0)};
  auto within{[](std::vector<graphics::snowflake> const &snow, double const distance){
    // offsets are in model units of two world units
    return std::ranges::count_if(snow, [&](graphics::snowflake const &flake){return flake.offset.length() * 2 < distance;});
  }};
  // denser near the eye: a sphere of a fourth of another's radius holds far more than its 64th of the flakes
  auto const near{within(flakes, 16'384)};
  auto const far{within(flakes, 65'536)};
  require(far > 1'000 && near > 100 && near * 64 > far * 4, "the snow is no denser near the eye");
  // the same place at the same time has the same flakes, whoever looks and whatever was drawn between
  graphics::falling_snow(open, {0, 0, 0}, 99, 0);
  auto const again{graphics::falling_snow(open, eye, 10, 0)};
  auto same{[](graphics::snowflake const &a, graphics::snowflake const &b){return a.offset == b.offset && a.diameter == b.diameter;}};
  require(std::ranges::equal(flakes, again, same), "the same moment's snow differs");
  // flakes stand in the world: an eye that moves sees those near it move the other way by as much, and time brings them down
  auto nearest{[](std::vector<graphics::snowflake> const &snow, graphics::snowflake const &flake, double const x, double const z){
    double best{std::numeric_limits<double>::max()};
    for(auto const &other : snow) {
      auto const offset{other.offset - flake.offset};
      if(other.diameter == flake.diameter) best = std::min(best, std::hypot(offset.x - x, offset.y, offset.z - z));
    }
    return best;
  }};
  auto const moved{graphics::falling_snow(open, {eye.x + 600, eye.y, eye.z}, 10, 0)};
  auto const later{graphics::falling_snow(open, eye, 10.1, 0)};
  unsigned int followed{0};
  for(auto const &flake : flakes) {
    if(flake.offset.length() * 2 > 6'000) continue;
    ++followed;
    require(nearest(moved, flake, -300, 0) < 0.01, "the snow moves with the eye");
    // a tenth of a second takes a flake 60 to 120 model units down, less or more of a wind and sway of under 60
    require(nearest(later, flake, 35, -90) < 75, "the snow does not fall");
  }
  require(followed > 5, "no flakes are near the eye");
  // none nearer than asked, below the ground or over its top
  for(double const clear : {400.0, 4'000.0}) {
    for(unsigned int second{0}; second != 50; ++second) require(within(graphics::falling_snow(open, eye, second, clear), clear) == 0, "snow falls against the eye");
  }
  for(auto const &flake : graphics::falling_snow(open, {0, 0, 1'000}, 3, 0)) require(1'000 + flake.offset.z * 2 > 0, "snow falls below the ground");
  for(auto const &flake : graphics::falling_snow(open, {0, 0, 399'000}, 3, 0)) require(399'000 + flake.offset.z * 2 < 400'000, "snow falls from over its top");
  require(graphics::falling_snow(open, {0, 0, 5'000'000}, 3, 0).empty(), "snow falls round an eye far over it");
  // none under a shelter, and as much as ever outside it
  auto level{[](maths::world_position const &low, maths::world_position const &high){
    return resources::snow_shelter{.corners{{{low.x, low.y, high.z}, {high.x, low.y, high.z}, {high.x, high.y, high.z}, {low.x, high.y, high.z}}}};
  }};
  resources::snowfall const sheltered{.top{400'000}, .shelters{level({980'000, 1'480'000, 0}, {1'020'000, 1'520'000, 300'000})}};
  auto const round{graphics::falling_snow(sheltered, eye, 10, 0)};
  auto inside{[](graphics::snowflake const &flake){
    return std::abs(flake.offset.x) < 10'000 && std::abs(flake.offset.y) < 10'000 && flake.offset.z < 50'000;
  }};
  require(std::ranges::none_of(round, inside), "snow falls under a shelter");
  require(std::ssize(round) == std::ssize(flakes) - std::ranges::count_if(flakes, inside), "a shelter keeps the snow off the world outside it");
  // one that slopes, on a wall that slants, is no higher nor wider than its corners, whichever way round they go: a square stood on its
  // corner, 40,000 from its middle to each, rising from 150,000 at its west to 250,000 at its east
  resources::snow_shelter slanting{.corners{{{960'000, 1'500'000, 150'000}, {1'000'000, 1'460'000, 200'000}, {1'040'000, 1'500'000, 250'000}, {1'000'000, 1'540'000, 200'000}}}};
  auto beneath{[](graphics::snowflake const &flake){
    return std::abs(flake.offset.x) + std::abs(flake.offset.y) < 20'000 && flake.offset.z < flake.offset.x * 1.25;
  }};
  for(unsigned int way{0}; way != 2; ++way) {
    auto const dry{graphics::falling_snow({.top{400'000}, .shelters{slanting}}, eye, 10, 0)};
    require(std::ranges::any_of(flakes, beneath) && std::ranges::none_of(dry, beneath), "snow falls under a sloping shelter");
    require(std::ssize(dry) == std::ssize(flakes) - std::ranges::count_if(flakes, beneath), "a sloping shelter keeps the snow off the world outside it");
    std::ranges::reverse(slanting.corners);
  }
  // across the world's ends the snow is whole: about as much round an eye there as elsewhere
  auto const ends{graphics::falling_snow(open, {std::numeric_limits<int32_t>::max() - 100, 0, 200'000}, 10, 0)};
  auto const east{std::ranges::count_if(ends, [](auto const &flake){return flake.offset.x > 0;})};
  require(east * 10 > std::ssize(ends) * 4 && east * 10 < std::ssize(ends) * 6, "the snow stops at the world's end");
  // and a shelter just across them keeps it out: from the world's west end to 40,000 east of it, seen from its east end
  int32_t constexpr west_end{std::numeric_limits<int32_t>::min()};
  resources::snowfall const beyond{.top{400'000}, .shelters{level({west_end, -20'000, 0}, {west_end + 40'000, 20'000, 400'000})}};
  auto across{[](graphics::snowflake const &flake){
    return flake.offset.x * 2 > 102 && flake.offset.x * 2 < 40'100 && std::abs(flake.offset.y * 2) < 20'000;
  }};
  auto const seam{graphics::falling_snow(beyond, {std::numeric_limits<int32_t>::max() - 100, 0, 200'000}, 10, 0)};
  require(std::ranges::any_of(ends, across) && std::ranges::none_of(seam, across), "snow falls under a shelter across the world's end");
  // nor does any sway into one that begins just past where the furthest flakes hang
  maths::world_position constexpr far_off{399'712, 149'374, 334'226};
  resources::snowfall const past{.top{400'000}, .shelters{level({far_off.x + 262'200, -400'000, 0}, {far_off.x + 300'000, 700'000, 400'000})}};
  auto swept{[](graphics::snowflake const &flake){return flake.offset.x * 2 > 262'200;}};
  require(std::ranges::any_of(graphics::falling_snow(open, far_off, 0, 0), swept) && std::ranges::none_of(graphics::falling_snow(past, far_off, 0, 0), swept),
          "snow sways under a shelter past its reach");
  // one whose corners aren't quite in one plane is the plane between them, which rises over its highest corner, by 249 here
  maths::world_position constexpr high_up{0, 0, 100'000};
  resources::snow_shelter const twisted{.corners{{{8'490, -8'867, 93'586}, {9'490, -8'867, 93'585}, {9'490, -7'867, 92'586}, {8'490, -7'867, 93'585}}}};
  auto below{[](graphics::snowflake const &flake){
    double const x{flake.offset.x * 2 - 8'990};
    double const y{flake.offset.y * 2 + 8'367};
    return std::abs(x) < 500 && std::abs(y) < 500 && 100'000 + flake.offset.z * 2 < 93'335.5 - (x + y) / 2;
  }};
  require(std::ranges::any_of(graphics::falling_snow(open, high_up, 0, 0), [&](graphics::snowflake const &flake){return below(flake) && 100'000 + flake.offset.z * 2 >= 93'586;}),
          "no flake tries the top of a twisted shelter");
  require(std::ranges::none_of(graphics::falling_snow({.top{400'000}, .shelters{twisted}}, high_up, 0, 0), below), "snow falls under a twisted shelter's highest corner");
  // and one half the world wide keeps the snow out up to each end, whichever corner comes first and whichever way round they go
  int32_t constexpr quarter{1 << 30};
  auto wide{level({-quarter, -50'000, 0}, {quarter, 50'000, 400'000})};
  for(int32_t const side : {-1, 1}) {
    maths::world_position const past_end{side * (quarter + 1'000), 0, 200'000};
    auto within{[side](graphics::snowflake const &flake){return side * flake.offset.x * 2 < -1'000 && std::abs(flake.offset.y * 2) < 50'000;}};
    auto const all{graphics::falling_snow(open, past_end, 10, 0)};
    for(unsigned int way{0}; way != 8; ++way) {
      auto const kept{graphics::falling_snow({.top{400'000}, .shelters{wide}}, past_end, 10, 0)};
      require(std::ranges::none_of(kept, within) && std::ssize(kept) == std::ssize(all) - std::ranges::count_if(all, within), "a shelter half the world wide stands elsewhere");
      std::ranges::rotate(wide.corners, wide.corners.begin() + 1);
      if(way == 3) std::ranges::reverse(wide.corners);
    }
  }
}

// An awning or a canopy as it is drawn: a wide strip that slopes down from a wall and is seen from both sides.
struct awning {
  std::array<maths::world_position, 4> corners;
  int32_t lowest;

  double within(double const x, double const y) const {
    /// How far a place is inside the strip's sides, seen from above, whichever way round its corners go
    double least{std::numeric_limits<double>::infinity()};
    double most{-least};
    for(size_t i{0}; i != 4; ++i) {
      auto const &from{corners[i]};
      auto const &to{corners[(i + 1) % 4]};
      double const along_x{static_cast<double>(to.x) - from.x};
      double const along_y{static_cast<double>(to.y) - from.y};
      double const across{(along_x * (y - from.y) - along_y * (x - from.x)) / std::hypot(along_x, along_y)};
      least = std::min(least, across);
      most = std::max(most, across);
    }
    return std::max(least, -most);
  }
  double height(double const x, double const y) const {
    /// Its own height at a place, on the plane of three of its corners
    vec3<double> const from{corners[0]};
    vec3<double> const along{vec3<double>{corners[1]} - from};
    vec3<double> const up{vec3<double>{corners[3]} - from};
    double const across{along.x * up.y - along.y * up.x};
    double const s{((x - from.x) * up.y - (y - from.y) * up.x) / across};
    double const t{(along.x * (y - from.y) - along.y * (x - from.x)) / across};
    return from.z + along.z * s + up.z * t;
  }
  maths::world_position under(int32_t const height) const {
    return {std::midpoint(corners[0].x, corners[2].x), std::midpoint(corners[0].y, corners[2].y), height};
  }
};
std::vector<awning> awnings(world::theatre const &mall) {
  std::vector<awning> result;
  for(auto const &piece : mall.scenery->pieces) {
    auto const &model{mall.scenery->models[piece.model]};
    for(auto const &[shape, face] : std::views::zip(model.shapes, model.faces)) {
      auto const *const strip{std::get_if<resources::polygon>(&shape)};
      if(!strip || face || strip->vertices.size() != 4 || piece.attitude.heading != 0) continue;
      awning found{};
      for(auto const &[corner, vertex] : std::views::zip(found.corners, strip->vertices)) {
        corner = {piece.position.x + vertex.x * 2, piece.position.y + vertex.y * 2, piece.position.z + vertex.z * 2};
      }
      auto const [lowest, highest]{std::ranges::minmax(found.corners | std::views::transform(&maths::world_position::z))};
      found.lowest = lowest;
      auto const middle{found.under(0)};
      if(lowest >= 4'000 && highest <= 9'000 && highest - lowest >= 300 && found.within(middle.x, middle.y) >= 500) result.push_back(found);
    }
  }
  return result;
}

// The sides of the café tables' umbrellas as they are drawn near, each cut a little short of the pole, round which they meet.
std::vector<awning> umbrellas(world::theatre const &mall) {
  std::vector<awning> result;
  for(auto const &piece : mall.scenery->pieces) {
    auto const &model{mall.scenery->models[piece.model]};
    if(!model.name.starts_with("cafe_table_")) continue;
    // a quarter turn anticlockwise at most
    bool const turned{piece.attitude.heading != 0};
    for(auto const &shape : model.shapes) {
      auto const *const side{std::get_if<resources::polygon>(&shape)};
      if(!side || side->vertices.size() != 3 || side->vertices[0].z >= 2'000) continue;
      auto placed{[&](double const x, double const y, double const z){
        return maths::world_position{piece.position.x + static_cast<int32_t>((turned ? -y : x) * 2), piece.position.y + static_cast<int32_t>((turned ? x : y) * 2),
                                     piece.position.z + static_cast<int32_t>(z * 2)};
      }};
      auto between{[&](size_t const corner, double const share){
        auto const &rim{side->vertices[corner]};
        auto const &pole{side->vertices[2]};
        return placed(std::lerp(pole.x, rim.x, share), std::lerp(pole.y, rim.y, share), std::lerp(pole.z, rim.z, share));
      }};
      result.push_back({.corners{between(0, 1), between(1, 1), between(1, 0.02), between(0, 0.02)}, .lowest{between(0, 1).z}});
    }
  }
  return result;
}

void world_checks() {
  // The mall: a runway, its tower and four aircraft, one mission's five saucers, what the two on foot are about, which
  // tests/errands_checks.cpp plays, and all of it in the start's neighbourhood.
  auto const mall{world::load_theatre(mall_name)};
  auto count{[&](world::object_type const type){return std::ranges::count(mall.objects, type, &world::placed_object::type);}};
  using type = world::object_type;
  require(mall.scenery && mall.scenery->snow && !mall.scenery->snow->shelters.empty(), "it doesn't snow in the mall");
  require(count(type::aircraft) == 4 && count(type::control_tower) == 1 && count(type::generator_orb) == 0, "the mall is not a runway and its shops");
  require(count(type::objective_saucer) == 5 && mall.objects.size() == 30 && mall.missions.size() == 3, "the mall has more to fight than its mission's five saucers");
  require(std::ranges::all_of(mall.objects, [&](auto const &object){return world::in_active_neighbourhood(object.position, mall.start);}), "an object is outside the mall's neighbourhood");
  require(world::load_theatre(mall_name).scenery == mall.scenery, "the mall's scenery is parsed again for every copy");
  for(std::string_view const store : {"spaceys", "neiman_martians", "zoomingdales", "snowstrom", "restoration_spaceware"}) {
    require(std::ranges::any_of(mall.scenery->models, [&](auto const &model){return model.name.starts_with(store);}), "a big store is missing");
  }
  auto const solid{resources::solid_boxes(*mall.scenery)};
  // Each saucer waits over open ground, 100 above the highest roof and as far as two aircraft's lengths from any wall below,
  // well away from Santa, and in the mission's own words nobody else is in it.
  for(auto const &object : mall.objects | std::views::filter([](auto const &object){return object.type == type::objective_saucer;})) {
    auto const &at{object.position};
    require(std::hypot(at.x - 948'400.0, at.y - 1'152'000.0) > 250'000, "a saucer waits over Santa");
    for(auto const &box : solid | std::views::filter([](auto const &box){return !box.camera_only;})) {
      require(at.z > box.high.z + 10'000, "a saucer waits no higher than a roof");
      require(at.x < box.low.x - 10'400 || at.x > box.high.x + 10'400 || at.y < box.low.y - 10'400 || at.y > box.high.y + 10'400, "a saucer waits over a building");
    }
  }
  auto const &mission{mall.missions.front()};
  require(mission.title.contains("Present Danger") && std::ranges::none_of(solid, [&](auto const &box){
    return mission.position.x > box.low.x && mission.position.x < box.high.x && mission.position.y > box.low.y && mission.position.y < box.high.y;
  }), "the mall's mission doesn't start in the open");
  for(std::string_view const word : {"Santa", "child", "shopper", "people"}) {
    require(!mall.briefing.contains(word), "the mall's briefing brings its people into the fight");
  }
  // a roof over a walkway is solid down its slopes, and a slanting wall where it is drawn
  auto stopped{[&](maths::world_position const &at){
    return std::ranges::any_of(solid, [&](resources::solid_box const &box){
      return !box.camera_only && at.x > box.low.x && at.x < box.high.x && at.y > box.low.y && at.y < box.high.y && at.z > box.low.z && at.z < box.high.z;
    });
  }};
  struct {
    maths::world_position ridge;
    int32_t eaves;                                                             // from the ridge, eastward
    int32_t rise;
  } const roofs[]{{{939'600, 1'159'200, 21'600}, 21'600, 4'000}, {{926'800, 1'300'800, 17'400}, 10'400, 1'400}, {{1'042'800, 1'370'400, 22'200}, 9'600, 1'400}};
  for(auto const &[ridge, eaves, rise] : roofs) {
    for(int32_t const tenths : {0, 3, 6, 9}) {
      maths::world_position const slope{ridge.x + eaves * tenths / 10, ridge.y, ridge.z - rise * tenths / 10};
      require(stopped({slope.x, slope.y, slope.z - 20}), "a roof over a walkway isn't solid where it is drawn");
      require(!stopped({slope.x + 1'300, slope.y, slope.z - 1}), "a roof over a walkway is solid beside where it is drawn");
    }
  }
  require(stopped({646'400, 1'411'200, 31'800}) && !stopped({646'400, 1'411'200, 31'950}), "the roof garden isn't solid up to its ridge");
  require(stopped({617'480, 1'387'000, 1'000}) && !stopped({616'100, 1'387'000, 1'000}), "a slanting wall isn't solid where it is drawn");
  // it snows under no roof over a walkway, nor any awning or canopy that is drawn, whatever its shelter, and everywhere else as it would with none
  auto covers{awnings(mall)};
  require(covers.size() > 100, "the mall's awnings weren't found");
  auto level{[](resources::snow_shelter const &shelter){
    return std::ranges::all_of(shelter.corners, [&](maths::world_position const &corner){return corner.z == shelter.corners[0].z;});
  }};
  for(auto const &shelter : mall.scenery->snow->shelters | std::views::filter(level)) covers.push_back({.corners{shelter.corners}, .lowest{shelter.corners[0].z}});
  auto const sides{umbrellas(mall)};
  require(sides.size() == 14 * 8, "the mall's umbrellas weren't found");
  // from afar an umbrella is the same, as its shelters are
  auto triangles{[](resources::scenery_model const &model){
    std::vector<std::vector<maths::fixed_vector>> found;
    for(auto const &shape : model.shapes) {
      if(auto const *const side{std::get_if<resources::polygon>(&shape)}; side && side->vertices.size() == 3) found.push_back(side->vertices);
    }
    return found;
  }};
  for(auto const &model : mall.scenery->models | std::views::filter([](auto const &model){return model.name.starts_with("cafe_table_") && model.far_model;})) {
    auto const &far{mall.scenery->models[*model.far_model]};
    require(far.name.ends_with("_distant") || triangles(model) == triangles(far), "an umbrella changes shape over its shelters");
  }
  covers.append_range(sides);
  auto open{*mall.scenery->snow};
  open.shelters.clear();
  for(auto const &roof : covers | std::views::stride(3)) {
    maths::world_position const eye{roof.under(on_foot_height)};
    auto const falling{graphics::falling_snow(*mall.scenery->snow, eye, 5, 0)};
    auto next{falling.begin()};
    // those left are in the order of all of them
    for(auto const &flake : graphics::falling_snow(open, eye, 5, 0)) {
      vec3<double> const at{eye.x + flake.offset.x * 2, eye.y + flake.offset.y * 2, eye.z + flake.offset.z * 2};
      // how far under a roof, or past its sides or over it, whichever is furthest; an awning's shelter goes on to its wall, up to 200 further than is drawn
      auto depth{[&](awning const &over){return std::min(over.within(at.x, at.y), over.height(at.x, at.y) - at.z);}};
      if(next != falling.end() && next->offset == flake.offset) {
        ++next;
        require(depth(roof) < 10, "it snows under a roof in the mall");
      } else {
        require(std::ranges::any_of(covers, [&](awning const &over){return depth(over) > -210;}), "snow is missing where the mall has no roof");
      }
    }
    require(next == falling.end(), "the mall's roofs change the snow outside them");
  }
  // an umbrella is small, so several times are tried under each, right out to its rim
  unsigned int kept_out{0};
  for(auto const &umbrella : sides | std::views::chunk(8)) {
    maths::world_position const eye{umbrella[0].corners[2].x, umbrella[0].corners[2].y, on_foot_height};
    for(double const seconds : {2.0, 12.0, 18.0, 31.0}) {
      auto under{[&](graphics::snowflake const &flake){
        vec3<double> const at{eye.x + flake.offset.x * 2, eye.y + flake.offset.y * 2, eye.z + flake.offset.z * 2};
        return std::ranges::any_of(umbrella, [&](awning const &side){return side.within(at.x, at.y) > 10 && side.height(at.x, at.y) - at.z > 10;});
      }};
      kept_out += static_cast<unsigned int>(std::ranges::count_if(graphics::falling_snow(open, eye, seconds, 0), under));
      require(std::ranges::none_of(graphics::falling_snow(*mall.scenery->snow, eye, seconds, 0), under), "it snows under an umbrella in the mall");
    }
  }
  require(kept_out > 100, "too few flakes try the mall's umbrellas");
}

void christmas_checks() {
  /// The shops, Santa, the children, the tree and the shoppers are there, and those who walk never come into anything solid
  auto const mall{world::load_theatre(mall_name)};
  auto const &scenery{*mall.scenery};
  auto shown_by{[&](resources::scenery_stroller const &stroller, std::string_view const name){
    return std::ranges::any_of(stroller.frames, [&](unsigned int const frame){return scenery.models[frame].name.starts_with(name);});
  }};
  auto how_many{[&](std::string_view const name){
    return std::ranges::count_if(scenery.pieces, [&](auto const &piece){return scenery.models[piece.model].name.starts_with(name);})
      + std::ranges::count_if(scenery.strollers, [&](auto const &stroller){return shown_by(stroller, name);});
  }};
  require(how_many("santa_sign") == 1 && std::ranges::count_if(scenery.strollers, [&](auto const &stroller){return shown_by(stroller, "santa");}) == 1, "there isn't one Santa");
  require(how_many("child_") > 16 && how_many("shopper_") > 40 && how_many("tree_tiers") == 1, "there is no line for Santa, no crowd or no tree");
  // whoever stands or sits does so clear of the walls
  for(auto const &piece : scenery.pieces) {
    auto const &name{scenery.models[piece.model].name};
    if(!name.starts_with("child_") && !name.starts_with("shopper_") && !name.starts_with("cafe_table_")) continue;
    require(!resources::in_solid(scenery, {piece.position.x, piece.position.y, piece.position.z + 100}), "someone stands in a wall");
  }
  auto const solid{resources::solid_boxes(scenery)};
  unsigned int walkers{0};
  for(auto const &stroller : scenery.strollers) {
    if(stroller.loop.size() == 1) {
      auto const &at{stroller.loop[0]};
      require(shown_by(stroller, "tree_") || !resources::in_solid(scenery, {at.x, at.y, at.z + 100}), "someone waits in a wall");
      continue;
    }
    ++walkers;
    for(unsigned int second{0}; second != 400; ++second) {
      auto const at{graphics::stroll(stroller, second).position};
      require(std::ranges::none_of(solid, [&](resources::solid_box const &box){
        return !box.camera_only && at.x + 30 > box.low.x && at.x - 30 < box.high.x && at.y + 30 > box.low.y && at.y - 30 < box.high.y && at.z + 100 > box.low.z && at.z < box.high.z;
      }), "someone walks into a wall");
    }
  }
  require(walkers > 20, "nobody walks about");
}

void car_park_checks() {
  /// The car parks are the bare ground, marked but not covered; the marks leave the runway clear, stop nothing and are lower than a walking pilot's eye
  auto const mall{world::load_theatre(mall_name)};
  auto const &scenery{*mall.scenery};
  struct low_shape {
    std::vector<vec3<double>> corners;
    bool level;
  };
  std::vector<low_shape> marks;
  std::vector<low_shape> flat;                                                 // whatever lies level on the ground, a mark or not, as a slab would
  for(auto const &piece : scenery.pieces) {
    auto const &model{scenery.models[piece.model]};
    auto const marking{model.name.starts_with("marks_")};
    require(!marking || model.boxes.empty(), "a mark on the snow stops what meets it");
    for(auto const &shape : model.shapes) {
      auto const *const face{std::get_if<resources::polygon>(&shape)};
      require(face || !marking, "a mark on the snow isn't a polygon");
      if(!face) continue;
      low_shape found{.corners{}, .level = std::ranges::all_of(face->vertices, [&](auto const &vertex){return vertex.z == face->vertices[0].z;})};
      for(auto const &vertex : face->vertices) {
        found.corners.emplace_back(piece.position.x + vertex.x * 2.0, piece.position.y + vertex.y * 2.0, piece.position.z + vertex.z * 2.0);
        require(!marking || found.corners.back().z < on_foot_height, "a mark on the snow stands in a walking pilot's view");
      }
      if(found.level && found.corners[0].z < 200) flat.push_back(found);       // under the cars' bodies
      if(marking) marks.push_back(std::move(found));
    }
  }
  require(marks.size() > 1'000 && std::ranges::any_of(marks, [](low_shape const &each){return !each.level;}), "the car parks have no marks or no ploughed edges");
  auto runway{mall.objects | std::views::filter([](auto const &object){
    return object.type == world::object_type::runway_end || object.type == world::object_type::runway_end_1 || object.type == world::object_type::runway_piece;
  })};
  auto const [west, east]{std::ranges::minmax(runway | std::views::transform([](auto const &object){return object.position.x;}))};
  auto const middle{runway.front().position.y};
  for(auto const &each : marks) {
    // a piece's position is its west end
    if(std::ranges::none_of(each.corners, [&](auto const &corner){return corner.x > west - 25'000 && corner.x < east + 32'768 + 25'000;})) continue;
    // all of it is to one side of the runway: a flat one up to its edge, and ploughed snow not within 15 of the real mall's metres of its middle
    auto const [south, north]{std::ranges::minmax(each.corners | std::views::transform([](auto const &corner){return corner.y;}))};
    double const room{each.level ? 7'500.0 : 24'000.0};
    require(south - middle > room || middle - north > room, "a mark lies on the runway, or snow is ploughed up beside it");
  }
  auto covered{[&](double const x, double const y){
    return std::ranges::any_of(flat, [&](low_shape const &each){
      bool left{false};
      bool right{false};
      for(size_t i{0}; i != each.corners.size(); ++i) {
        auto const &a{each.corners[i]};
        auto const &b{each.corners[(i + 1) % each.corners.size()]};
        ((b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x) > 0 ? left : right) = true;
      }
      return left != right;
    });
  }};
  // within the west car park, and the north one between the runway and the shops
  struct {double west, south, east, north;} const car_parks[]{{649'200, 1'184'000, 689'200, 1'312'000}, {800'000, 1'580'000, 1'100'000, 1'615'000}};
  for(auto const &park : car_parks) {
    unsigned int marked{0};
    for(unsigned int row{0}; row != 40; ++row) {
      for(unsigned int column{0}; column != 40; ++column) {
        marked += covered(std::lerp(park.west, park.east, (column + 0.5) / 40), std::lerp(park.south, park.north, (row + 0.5) / 40)) ? 1 : 0;
      }
    }
    require(marked > 1'600 * 15 / 100 && marked < 1'600 * 35 / 100, "a car park isn't marked, or isn't bare snow");
  }
}

void hidden_checks() {
  /// What the mall's screens and faces leave out is out of sight: the picture is the same without them, but for a stray pixel along a face's edge
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const mall{world::load_theatre(mall_name)};
  auto changed{[&](auto const &change){
    auto result{mall};
    auto scenery{*mall.scenery};
    change(scenery);
    result.scenery = std::make_shared<resources::world_scenery const>(std::move(scenery));
    return result;
  }};
  // one deep under the ground hides nothing, and leaves the rest of the drawing as it is where there are screens
  auto const unscreened{changed([](resources::world_scenery &scenery){scenery.screens.assign(1, {.low{0, 0, -20'000}, .high{100, 100, -19'900}});})};
  auto const two_sided{changed([](resources::world_scenery &scenery){
    for(auto &model : scenery.models) std::ranges::fill(model.faces, std::nullopt);
  })};
  graphics::scene_settings settings;
  settings.resolution = {640, 350};
  graphics::scene_renderer renderer{geometry, cockpit};
  renderer.configure(settings);
  auto draw{[&](world::theatre const &theatre, graphics::camera const &view, render::framebuffer &frame){
    maths::random_source random{7};
    renderer.initialise(view.position, random);
    return renderer.render(theatre, view, 0, 0, random, frame);
  }};
  auto differing{[](render::framebuffer const &left, render::framebuffer const &right){
    size_t count{0};
    for(auto const &[a, b] : std::views::zip(left.pixels, right.pixels)) count += a.red != b.red || a.green != b.green || a.blue != b.blue ? 1 : 0;
    return count;
  }};
  render::framebuffer as_built;
  render::framebuffer other;
  size_t polygons{0};
  size_t without_screens{0};
  size_t without_faces{0};
  size_t edges{0};
  auto const walls{resources::solid_boxes(*mall.scenery)};
  unsigned int places{0};
  unsigned int views{0};
  // over the whole mall, from a walker's height to well above the roofs, looking every way, in both the cockpit's view and its mirror
  for(int32_t x{640'000}; x <= 1'240'000; x += 120'000) {
    for(int32_t y{760'000}; y <= 1'560'000; y += 100'000) {
      auto const number{static_cast<int32_t>(++places)};
      graphics::camera const view{
        .position{x + number * 7'919 % 60'000, y + number * 6'007 % 60'000, std::array{on_foot_height, 9'000, 14'000, 40'000, 120'000}[static_cast<size_t>(number % 5)]},
        .attitude{.heading{static_cast<maths::angle>(number * 23'456)}, .pitch{static_cast<maths::angle>(number % 5 == 4 ? 4'500 : 0)}},
        .cockpit{number % 3 == 0},
        .rear_view{number % 3 == 0},
      };
      // inside a building everything is drawn, which is checked below
      if(resources::in_solid(*mall.scenery, view.position)) continue;
      ++views;
      polygons += draw(mall, view, as_built).polygons;
      without_screens += draw(unscreened, view, other).polygons;
      require(differing(as_built, other) == 0, "a screen in the mall hides something in sight");
      without_faces += draw(two_sided, view, other).polygons;
      auto const strays{differing(as_built, other)};
      // an edge between a face in sight and one behind it can fall a pixel to either side
      require(strays < 640 * 350 / 700, "a face in the mall is seen from behind");
      edges += strays;
    }
  }
  // on foot under the awnings, looking up and out, each hanging edge is seen from behind; and past the corners of buildings, what stands off their walls
  std::vector<graphics::camera> on_foot{
    {.position{1'083'870, 960'140, on_foot_height}, .attitude{.heading{32'768}}, .cockpit{false}},
    {.position{1'024'410, 948'070, on_foot_height}, .cockpit{false}},
    {.position{1'356'070, 838'010, on_foot_height}, .attitude{.heading{32'768}}, .cockpit{false}},
    {.position{953'045, 1'449'623, on_foot_height}, .cockpit{false}},
  };
  for(auto const &strip : awnings(mall) | std::views::stride(7)) {
    for(auto const heading : {0, 16'384, 32'768, 49'152}) {
      on_foot.push_back({.position{strip.under(on_foot_height)}, .attitude{.heading{static_cast<maths::angle>(heading)}, .pitch{static_cast<maths::angle>(-8'192)}}, .cockpit{false}});
    }
  }
  for(auto const &view : on_foot) {
    draw(mall, view, as_built);
    draw(two_sided, view, other);
    require(differing(as_built, other) < 640 * 350 / 700, "what stands off a wall in the mall is not seen from behind");
  }
  // a building is solid right through, and just where two of its boxes meet
  for(auto const &wall : walls) {
    if(wall.camera_only || wall.high.z < 10'000 || wall.low.z > 0) continue;
    maths::world_position const side{std::midpoint(wall.low.x, wall.high.x), wall.high.y, on_foot_height};
    bool const met{std::ranges::any_of(walls, [&](resources::solid_box const &other){return !other.camera_only && other.low.y == side.y && other.low.x < side.x && other.high.x > side.x;})};
    if(met) require(resources::in_solid(*mall.scenery, side), "the inside of a building is outside where its boxes meet");
  }
  // a pilot who comes down through a roof stands inside it: its walls show from there, no screen hides anything, and it doesn't snow
  graphics::camera const inside{.position{1'046'000, 1'505'000, on_foot_height}, .attitude{.heading{8'192}}, .cockpit{false}};
  auto among_the_shops{on_foot | std::views::take(4)};
  require(resources::in_solid(*mall.scenery, inside.position)
       && std::ranges::none_of(among_the_shops, [&](graphics::camera const &view){return resources::in_solid(*mall.scenery, view.position);}), "the inside of a building is misjudged");
  // what is solid ends where it is seen to: in front of the crab over Hermits, on a slanting wall, and beside the top of the tree
  auto const &tree{*std::ranges::find(mall.scenery->pieces, std::string{"tree_tiers"}, [&](resources::scenery_piece const &piece){return mall.scenery->models[piece.model].name;})};
  auto tree_solid{[&](int32_t const east, int32_t const height, int32_t const north = 0){
    return resources::in_solid(*mall.scenery, {tree.position.x + east, tree.position.y + north, height});
  }};
  require(!resources::in_solid(*mall.scenery, {1'068'262, 974'262, 15'000}), "the air in front of a shop's roof is solid");
  require(tree_solid(0, 15'000) && tree_solid(3'000, 3'000) && !tree_solid(1'600, 30'000), "the Christmas tree isn't solid within its branches alone");
  require(tree_solid(3'640, 500, -6'440) && !tree_solid(5'900, 2'000, 3'430), "the presents round the Christmas tree aren't what is solid there");
  // a walking pilot, who stops 300 off what is solid, stays out of a window on a slanting wall right to its ends: Crabapple's, just within its glass
  auto kept_out{[&](maths::world_position const &place){
    return std::ranges::any_of(walls, [&](resources::solid_box const &box){
      return !box.camera_only && std::ranges::all_of(std::array{0u, 1u, 2u}, [&](unsigned int const axis){return place[axis] > box.low[axis] - 300 && place[axis] < box.high[axis] + 300;});
    });
  }};
  require(kept_out({1'014'632, 957'380, on_foot_height}) && kept_out({1'002'257, 969'755, on_foot_height}), "a walking pilot can step into the end of a shop's window");
  auto const flakes{draw(mall, inside, as_built).discs};
  for(auto const &theatre : {two_sided, unscreened}) {
    draw(theatre, inside, other);
    require(differing(as_built, other) == 0, "the inside of a building in the mall isn't whole");
  }
  auto const dry{changed([](resources::world_scenery &scenery){scenery.snow.reset();})};
  require(draw(dry, inside, other).discs == flakes, "it snows inside a building in the mall");
  // inside whatever stops nothing, such as a parked car, its faces are seen from behind
  std::set<unsigned int> entered;
  for(auto const &piece : mall.scenery->pieces) {
    auto const &model{mall.scenery->models[piece.model]};
    auto const &[low, high]{model.bounds};
    // half-way up it, over the piece's own place, or at a walker's eye over what is lower than that; the ground is too flat to be in
    auto const top{piece.position.z + static_cast<int32_t>(high.z * 2)};
    graphics::camera const view{.position{piece.position.x, piece.position.y, top < on_foot_height ? on_foot_height : piece.position.z + static_cast<int32_t>(low.z + high.z)}, .cockpit{false}};
    if(high.z - low.z < 100 || std::ranges::none_of(model.faces, [](auto const &face){return face.has_value();}) || resources::in_solid(*mall.scenery, view.position)) continue;
    if(!entered.insert(piece.model).second) continue;
    draw(mall, view, as_built);
    draw(two_sided, view, other);
    require(differing(as_built, other) < 640 * 350 / 700, "a thing in the mall vanishes for an eye inside it");
  }
  require(entered.size() > 10, "the mall has nothing to be inside of");
  require(edges < size_t{640} * 350 * views / 5'000, "the mall's faces are seen from behind");
  require(polygons * 10 < without_screens * 9 && polygons * 10 < without_faces * 9, "the mall's screens and faces leave out almost nothing");
}

void rendering_checks() {
  /// The CPU renderer draws the snow, takes nothing from the random stream for it, and stays within a polygon budget
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const mall{world::load_theatre(mall_name)};
  auto dry{mall};
  auto without{*mall.scenery};
  without.snow.reset();
  dry.scenery = std::make_shared<resources::world_scenery const>(std::move(without));
  auto draw{[&](world::theatre const &theatre, graphics::camera const &view, render::framebuffer &frame){
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    renderer.initialise(view.position, random);
    return renderer.render(theatre, view, 0, 0, random, frame);
  }};
  render::framebuffer snowy;
  render::framebuffer clear;
  // down the long walk, over the middle of the mall from its south-west, and in the plaza
  struct {
    graphics::camera view;
    unsigned int most;
  } const views[]{
    {{.position{926'800, 1'504'000, 9'000}, .attitude{.heading{49'152}}, .cockpit{false}}, 2'300},
    {{.position{646'000, 752'000, 260'000}, .attitude{.heading{9'400}, .pitch{3'700}}, .cockpit{false}}, 2'900},
    {{.position{982'000, 1'016'000, 12'000}, .attitude{.heading{59'500}}, .cockpit{false}}, 1'800},
  };
  for(auto const &[view, most] : views) {
    auto const with{draw(mall, view, snowy)};
    auto const bare{draw(dry, view, clear)};
    require(with.discs > bare.discs + 300, "no snow falls in view");
    require(with.polygons == bare.polygons && with.objects == bare.objects && with.polygons < most, "the mall draws more than its budget of polygons");
    auto const changed{std::ranges::count_if(std::views::iota(size_t{0}, snowy.pixels.size()), [&](size_t const index){
      auto const &a{snowy.pixels[index]};
      auto const &b{clear.pixels[index]};
      return a.red != b.red || a.green != b.green || a.blue != b.blue;
    })};
    require(changed > 200 && changed < 640 * 350 / 20, "the falling snow is not seen, or hides the view");
  }
  // in the cockpit's view, and more of it in its mirror
  graphics::camera ahead{.position{926'800, 1'504'000, 9'000}, .attitude{.heading{49'152}}, .rear_view{false}};
  auto flakes_in{[&](graphics::camera const &view){return draw(mall, view, snowy).discs - draw(dry, view, clear).discs;}};
  auto const without_mirror{flakes_in(ahead)};
  ahead.rear_view = true;
  require(without_mirror > 300 && flakes_in(ahead) > without_mirror + 50, "no snow falls in the cockpit's view, or in its mirror");
  // an eye in an aircraft has more room about it than a camera outside one or a walker's eye
  auto in_an_aircraft{views[2].view};
  in_an_aircraft.body = world::placed_object{.type{world::object_type::aircraft}};
  in_an_aircraft.body->position = in_an_aircraft.position;
  auto outside{in_an_aircraft};
  outside.body->position.x += 5'000;
  auto on_foot{in_an_aircraft};
  on_foot.body->type = world::object_type::ground_crew;
  auto const free{draw(mall, views[2].view, snowy).discs};
  require(draw(mall, in_an_aircraft, snowy).discs < free, "it snows in an aircraft");
  require(draw(mall, outside, snowy).discs == free && draw(mall, on_foot, snowy).discs == free, "the snow keeps away from an eye outside an aircraft");
  // Santa's hand, as the session's clock goes on, and the same again at the same time; seen from in front, without the snow.
  graphics::camera santa{.position{948'400, 1'168'000, 3'800}, .attitude{.heading{49'152}}, .cockpit{false}};
  auto drawn_at{[&](double const elapsed, render::framebuffer &frame){
    santa.elapsed = elapsed;
    draw(dry, santa, frame);
  }};
  auto same{[&]{
    return std::ranges::equal(snowy.pixels, clear.pixels, [](auto const &a, auto const &b){return a.red == b.red && a.green == b.green && a.blue == b.blue;});
  }};
  drawn_at(0.1, snowy);
  drawn_at(0.55, clear);
  require(!same(), "Santa doesn't wave");
  drawn_at(0.1, clear);
  require(same(), "the mall's people are elsewhere at the same time");
  // The renderer's own random stream places the stars, whenever it is given another number of the ground's dots: after a
  // view of the snow they are where they are after one of the dry mall.
  auto const midnight{world::load_theatre("other_worlds/midnight")};
  auto sky{views[0].view};
  sky.attitude.pitch = 57'344;
  auto stars_after{[&](world::theatre const &first, render::framebuffer &frame){
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    renderer.initialise(views[0].view.position, random);
    renderer.render(first, views[0].view, 0, 0, random, frame);
    settings.ground_points /= 2;
    renderer.configure(settings);
    renderer.render(midnight, sky, 0, 0, random, frame);
  }};
  stars_after(mall, snowy);
  stars_after(dry, clear);
  require(std::ranges::equal(snowy.pixels, clear.pixels, [](auto const &a, auto const &b){return a.red == b.red && a.green == b.green && a.blue == b.blue;}),
          "the snow drew from the random stream");
  // the map has no snow
  graphics::camera map{views[0].view};
  map.map_mode = true;
  map.map_position = map.position;
  require(draw(mall, map, snowy).discs == draw(dry, map, clear).discs, "it snows on the map");
}

void flight_checks() {
  // A free flight starts on foot beside the runway, boards, and takes off eastward down it unhurt.
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto const mall{world::load_theatre(mall_name)};
  game::session flight{geometry, mall};
  for(unsigned int frame{0}; frame != 8 && flight.player() == game::player_mode::on_foot; ++frame) flight.advance({});
  auto const &craft{flight.craft()};
  require(flight.player() == game::player_mode::in_aircraft && craft.on_ground && craft.attitude.heading == 0, "a free flight in the mall does not start on its runway");
  auto const east{std::ranges::find(mall.objects, world::object_type::runway_end, &world::placed_object::type)->position};
  game::input_state const takeoff{.stick{.pitch{100}}, .throttle_up{true}};
  for(unsigned int frame{0}; frame != 1200 && craft.on_ground; ++frame) flight.advance(takeoff);
  require(!craft.on_ground && craft.position.x < east.x && flight.aircraft_damage().total == 0, "a free flight in the mall does not take off down its runway");
  // the scripted flight down the long walk, between the shops, unhurt under the canopy to short of the pavilion
  auto const *const scene{game::find_flight_scene("snowmall-walk")};
  require(scene && scene->world == mall_name, "the mall's scripted flight is missing");
  game::session flown{geometry, mall};
  game::scripted_flight scripted{*scene};
  scripted.start(flown);
  while(!scripted.finished()) {
    scripted.advance(flown, game::scripted_flight::update_seconds);
    auto const &position{flown.craft().position};
    require(std::abs(position.x - 926'800) < 2'000 && position.z > 7'000 && position.z < 12'000, "the scripted flight left the long walk's middle");
  }
  require(flown.aircraft_damage().total == 0 && flown.player() == game::player_mode::in_aircraft, "the scripted flight was hurt");
  require(flown.craft().position.y < 1'280'000 && flown.craft().position.y > 1'174'400, "the scripted flight ends short of the canopy, or at the pavilion");
  // and the shops are solid: the same flight into the front of the shops beside the walk ends there
  auto astray{*scene};
  astray.start.x = 9'900;
  game::session crashed{geometry, mall};
  game::scripted_flight straying{astray};
  straying.start(crashed);
  while(!straying.finished()) straying.advance(crashed, game::scripted_flight::update_seconds);
  require(crashed.craft().position.y > 1'440'000, "an aircraft flew through the shops");
}

} // anonymous namespace

int main() try {
  format_checks();
  snowfall_checks();
  world_checks();
  christmas_checks();
  car_park_checks();
  hidden_checks();
  rendering_checks();
  flight_checks();
  std::cout << "The mall, its falling snow and its flights checked" << std::endl;
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
