#include "world_scenery.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <utility>
#include "maths/integer.h"
#include "resources/model_text.h"

namespace corncob::resources {

namespace {

double shape_reach(std::vector<primitive> const &shapes) {
  /// The furthest any corner, point or disc's edge lies from the model's origin, unclamped, for the draw distance
  double result{0};
  for(auto const &shape : shapes) {
    for_each_extent(shape, [&result](maths::fixed_vector const &point, int const radius){
      result = std::max(result, std::hypot(static_cast<double>(point.x), static_cast<double>(point.y), static_cast<double>(point.z)) + radius);
    });
  }
  return result;
}

face_plane plane_of(polygon const &face) {
  /// By the area of its shadow along each axis, which is the plane's own for a face whose corners stray from it by their rounding
  vec3<double> normal{0, 0, 0};
  vec3<double> middle{0, 0, 0};
  for(size_t i{0}; i != face.vertices.size(); ++i) {
    vec3<double> const a{face.vertices[i]};
    vec3<double> const b{face.vertices[(i + 1) % face.vertices.size()]};
    normal += vec3<double>{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
    middle += a;
  }
  return {.normal{vec3<double>{normal}}, .offset{(normal.x * middle.x + normal.y * middle.y + normal.z * middle.z) / static_cast<double>(face.vertices.size())}};
}

step_path::point placed(vec3<int32_t> const &corner, scenery_piece const &piece) {
  /// Model units are two world units; a quarter turn takes x to y and y to minus x, as the renderer turns a piece
  auto const quarters{static_cast<unsigned int>((static_cast<uint16_t>(piece.attitude.heading) + 8192u) / 16384u % 4)};
  int64_t x{corner.x};
  int64_t y{corner.y};
  for(unsigned int turn{0}; turn != quarters; ++turn) x = -std::exchange(y, x);
  return {piece.position.x + 2 * x, piece.position.y + 2 * y, piece.position.z + 2 * static_cast<int64_t>(corner.z)};
}

step_path::bounds placed(scenery_box const &box, scenery_piece const &piece) {
  auto const a{placed(box.low, piece)};
  auto const b{placed(box.high, piece)};
  return {
    .low{std::min(a[0], b[0]), std::min(a[1], b[1]), a[2]},
    .high{std::max(a[0], b[0]), std::max(a[1], b[1]), b[2]},
  };
}

bool within_world(step_path::point const &corner) {
  return std::ranges::all_of(corner, [](int64_t const value){return std::in_range<int32_t>(value);});
}

maths::world_position narrowed(step_path::point const &corner) {
  /// A placed corner, which the reader has checked is within the world's coordinates
  return {static_cast<int32_t>(corner[0]), static_cast<int32_t>(corner[1]), static_cast<int32_t>(corner[2])};
}

solid_box standing(scenery_box const &box, scenery_piece const &piece) {
  auto const [low, high]{placed(box, piece)};
  return {.low{narrowed(low)}, .high{narrowed(high)}, .camera_only{box.camera_only}};
}

snow_shelter standing(snow_shelter const &shelter, scenery_piece const &piece) {
  snow_shelter result;
  std::ranges::transform(shelter.corners, result.corners.begin(), [&](vec3<int32_t> const &corner){return narrowed(placed(corner, piece));});
  return result;
}

bool convex(snow_shelter const &shelter) {
  /// Whether its corners go round one way, seen from above, with no three of them on a line
  auto turns_left{[&](size_t const i){
    auto const &a{shelter.corners[i]};
    auto const &b{shelter.corners[(i + 1) % 4]};
    auto const &c{shelter.corners[(i + 2) % 4]};
    // a shelter is at most 2^30 across, so that none of this overflows
    return (static_cast<int64_t>(b.x) - a.x) * (static_cast<int64_t>(c.y) - b.y) - (static_cast<int64_t>(b.y) - a.y) * (static_cast<int64_t>(c.x) - b.x);
  }};
  std::array constexpr sides{size_t{0}, size_t{1}, size_t{2}, size_t{3}};
  return std::ranges::all_of(sides, [&](size_t const i){return turns_left(i) > 0;}) || std::ranges::all_of(sides, [&](size_t const i){return turns_left(i) < 0;});
}

} // anonymous namespace

world_scenery parse_world_scenery(std::string_view const text) {
  /// Statements one to a line: palette colours, then models, each followed by its shapes, and the pieces that place them
  world_scenery result;
  auto unboxed{[](scenery_model const &model){return model.boxes.empty() && model.shelters.empty() && model.screens.empty();}};
  std::optional<size_t> open_model;                                            // the model that shape statements add to
  unsigned int open_model_line{0};
  auto finish_model{[&]{
    if(!open_model) return;
    auto &model{result.models[*open_model]};
    if(model.shapes.empty() && unboxed(model)) {
      throw std::invalid_argument{std::format("scenery line {}: model \"{}\" has no shapes or boxes", open_model_line, model.name)};
    }
    model.reach = shape_reach(model.shapes);
    model.bounds = shape_bounds(model.shapes);
  }};
  bool open_stroller{false};                                                   // the last stroller takes more points
  unsigned int open_stroller_line{0};
  auto near_enough{[](maths::world_position const &a, maths::world_position const &b){
    return std::ranges::all_of(std::array{0u, 1u, 2u}, [&](unsigned int const axis){return std::abs(static_cast<int64_t>(a[axis]) - b[axis]) <= 1'000'000;});
  }};
  auto finish_stroller{[&]{
    if(!open_stroller) return;
    open_stroller = false;
    auto const &loop{result.strollers.back().loop};
    if(loop.empty()) throw std::invalid_argument{std::format("scenery line {}: the stroller goes through no point", open_stroller_line)};
    if(!near_enough(loop.back(), loop.front())) {
      throw std::invalid_argument{std::format("scenery line {}: the stroller's last point is over 1000000 from its first", open_stroller_line)};
    }
  }};
  model_text::for_each_statement(text, "scenery", "scenery", "scenery", [&](model_text::statement const &statement){
    auto const line{statement.words};
    auto const keyword{line.front()};
    auto named{[&](std::string_view const name){
      return std::ranges::find(result.models, name, &scenery_model::name);
    }};
    auto coordinate{[&](size_t const index){
      return static_cast<int32_t>(statement.value(index, std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max(), "a position"));
    }};
    auto heading{[&](size_t const index){
      return static_cast<maths::angle>(std::lround(static_cast<double>(statement.value(index, -360, 360, "a heading in degrees")) * 65536.0 / 360.0));
    }};
    if(keyword != "through") finish_stroller();
    if(keyword == "colour") {
      if(line.size() != 5) throw statement.fail("colour takes a palette colour and its red, green and blue, 0 to 63 each");
      auto const index{static_cast<size_t>(statement.value(1, 0, 15, "a palette colour"))};
      if(index == 2 || index == 11) throw statement.fail("colours 2 and 11 are each tile's own ground and sky");
      if(result.colours[index]) throw statement.fail("the colour is set twice");
      std::array<uint8_t, 3> value{0, 0, 0};
      for(size_t channel{0}; channel != 3; ++channel) value[channel] = static_cast<uint8_t>(statement.value(2 + channel, 0, 63, "a colour's channel"));
      result.colours[index] = value;
    } else if(keyword == "snow") {
      if(line.size() != 2) throw statement.fail("snow takes the height it falls from");
      if(result.snow) throw statement.fail("the snow is set twice");
      result.snow = {.top{static_cast<int32_t>(statement.value(1, 1, 1 << 30, "a height in world units"))}, .shelters{}};
    } else if(keyword == "model") {
      if(line.size() != 2) throw statement.fail("model takes one name");
      if(named(line[1]) != result.models.end()) throw statement.fail("the model is named twice");
      finish_model();
      open_model = result.models.size();
      open_model_line = statement.line;
      result.models.emplace_back().name = line[1];
    } else if(keyword == "place") {
      if(line.size() != 6) throw statement.fail("place takes a model's name, its position x y z and its heading");
      auto const model{named(line[1])};
      if(model == result.models.end()) throw statement.fail(std::format("no model is named \"{}\" before it is placed", line[1]));
      finish_model();
      open_model.reset();
      auto const degrees{statement.value(5, -360, 360, "a heading in degrees")};
      // a box keeps its sides along the world's axes, as the original's collision boxes do
      if(!unboxed(*model) && degrees % 90 != 0) throw statement.fail("a model with boxes or shelters turns by whole quarter turns alone");
      scenery_piece const piece{
        .model{static_cast<unsigned int>(model - result.models.begin())},
        .position{coordinate(2), coordinate(3), coordinate(4)},
        .attitude{.heading{heading(5)}},
      };
      // a box is whole where it stands, never split by the world's ends nor cut short at them
      auto fits{[&](vec3<int32_t> const &corner){return within_world(placed(corner, piece));}};
      auto const boxes{std::array{std::span<scenery_box const>{model->boxes}, std::span<scenery_box const>{model->screens}}};
      if(!std::ranges::all_of(boxes | std::views::join, [&](scenery_box const &box){return fits(box.low) && fits(box.high);})
         || !std::ranges::all_of(model->shelters | std::views::transform(&snow_shelter::corners) | std::views::join, fits)) {
        throw statement.fail("the model's boxes or shelters reach past the world's ends from here");
      }
      result.pieces.push_back(piece);
    } else if(keyword == "stroll") {
      if(line.size() < 6) throw statement.fail("stroll takes a heading, a speed, a start, a frame's time and the models of its frames");
      if(line.size() > 5 + 16) throw statement.fail("a stroller has 16 frames at most");
      finish_model();
      open_model.reset();
      scenery_stroller stroller{
        .loop{},
        .speed{static_cast<double>(statement.value(2, 0, 100'000, "a speed in world units a second"))},
        .start{static_cast<double>(statement.value(3, 0, 100'000'000, "a start in hundredths of a second")) / 100},
        .frame_time{static_cast<double>(statement.value(4, 1, 100'000, "a frame's time in hundredths of a second")) / 100},
        .frames{},
        .heading{heading(1)},
      };
      for(auto const &name : line.subspan(5)) {
        auto const model{named(name)};
        if(model == result.models.end()) throw statement.fail(std::format("no model is named \"{}\" before it strolls", name));
        // boxes stand where the world is read, and nothing in the game would see one move
        if(!model->boxes.empty() || !model->shelters.empty()) throw statement.fail("a stroller's models have no boxes or shelters");
        stroller.frames.push_back(static_cast<unsigned int>(model - result.models.begin()));
      }
      result.strollers.push_back(std::move(stroller));
      open_stroller = true;
      open_stroller_line = statement.line;
    } else if(keyword == "through") {
      if(!open_stroller) throw statement.fail("through follows the stroller it belongs to");
      if(line.size() != 4) throw statement.fail("through takes a position x y z");
      auto &loop{result.strollers.back().loop};
      if(loop.size() == 64) throw statement.fail("a stroller goes through 64 points at most");
      maths::world_position const point{coordinate(1), coordinate(2), coordinate(3)};
      if(!loop.empty() && !near_enough(loop.back(), point)) throw statement.fail("a stroller's points are at most 1000000 apart on each axis");
      loop.push_back(point);
    } else if(keyword == "far") {
      if(line.size() != 3) throw statement.fail("far takes the name of the model drawn from afar and the distance it is drawn from");
      if(!open_model) throw statement.fail("far follows the model it belongs to");
      auto &model{result.models[*open_model]};
      if(model.far_model) throw statement.fail("the model has a far model already");
      auto const far{named(line[1])};
      if(far == result.models.end() || far - result.models.begin() == static_cast<std::ptrdiff_t>(*open_model)) {
        throw statement.fail(std::format("no model is named \"{}\" before this one", line[1]));
      }
      // a piece's boxes are its own model's, wherever it is seen from
      if(!unboxed(*far)) throw statement.fail("a far model has no boxes or shelters");
      model.far_model = static_cast<unsigned int>(far - result.models.begin());
      model.far_distance = static_cast<double>(statement.value(2, 1, 1 << 30, "a distance in world units"));
    } else if(keyword == "solid" || keyword == "camera_block" || keyword == "screen") {
      if(line.size() != 7) throw statement.fail(std::format("{} takes its lowest corner x y z and its highest", keyword));
      if(!open_model) throw statement.fail("a box follows the model it belongs to");
      scenery_box box{.camera_only{keyword == "camera_block"}};
      for(unsigned int axis{0}; axis != 3; ++axis) {
        // boxes are never drawn, so they may reach further than a shape, as far as a world's coordinates go
        box.low[axis] = static_cast<int32_t>(statement.value(1 + axis, -(1 << 30), 1 << 30, "a box's corner"));
        box.high[axis] = static_cast<int32_t>(statement.value(4 + axis, -(1 << 30), 1 << 30, "a box's corner"));
        if(box.low[axis] >= box.high[axis]) throw statement.fail("a box's highest corner is above its lowest on every axis");
        // a model unit is two world units: half the world across at most, so that a step meets the box from either side
        if(static_cast<int64_t>(box.high[axis]) - box.low[axis] > 1 << 30) throw statement.fail("a box is half the world across at most");
      }
      auto &model{result.models[*open_model]};
      if(keyword == "screen") {
        model.screens.push_back(box);
      } else {
        model.boxes.push_back(box);
      }
    } else if(keyword == "shelter") {
      if(line.size() != 13) throw statement.fail("shelter takes the four corners of a roof, x y z each");
      if(!open_model) throw statement.fail("a shelter follows the model it belongs to");
      snow_shelter shelter;
      for(unsigned int axis{0}; axis != 3; ++axis) {
        // as far as a box's corners, and no further across
        for(size_t corner{0}; corner != 4; ++corner) {
          shelter.corners[corner][axis] = static_cast<int32_t>(statement.value(1 + corner * 3 + axis, -(1 << 30), 1 << 30, "a shelter's corner"));
        }
        auto const [low, high]{std::ranges::minmax(shelter.corners | std::views::transform([axis](vec3<int32_t> const &corner){return corner[axis];}))};
        if(static_cast<int64_t>(high) - low > 1 << 30) throw statement.fail("a shelter is half the world across at most");
      }
      if(!convex(shelter)) throw statement.fail("a shelter's corners go round a convex shape, seen from above");
      result.models[*open_model].shelters.push_back(shelter);
    } else if(keyword != "face" && !model_text::is_shape(keyword)) {
      throw statement.fail(std::format("unknown statement \"{}\"", keyword));
    } else if(!open_model) {
      throw statement.fail("a shape follows the model it belongs to");
    } else {
      auto &model{result.models[*open_model]};
      // a face is written as a polygon is
      std::vector<std::string_view> words{line.begin(), line.end()};
      if(keyword == "face") words.front() = "polygon";
      model_text::read_shape({.words{words}, .source{statement.source}, .line{statement.line}}, model.shapes);
      auto &plane{model.faces.emplace_back()};
      if(keyword == "face") {
        plane = plane_of(std::get<polygon>(model.shapes.back()));
        if(plane->normal == vec3<double>{0, 0, 0}) throw statement.fail("a face's corners are not all on one line");
      }
      // the original's colour variables are set as each object is drawn, so scenery, drawn before the objects, takes none
      if(*model_text::number(line[1]) > 255) throw statement.fail("scenery's colours are 0 to 255, never a colour variable");
    }
  });
  finish_model();
  finish_stroller();
  for(auto const &piece : result.pieces) {
    auto const &model{result.models[piece.model]};
    if(result.snow) {
      for(auto const &shelter : model.shelters) result.snow->shelters.push_back(standing(shelter, piece));
    }
    for(auto const &box : model.screens) result.screens.push_back(standing(box, piece));
  }
  return result;
}

std::vector<solid_box> solid_boxes(world_scenery const &scenery) {
  std::vector<solid_box> result;
  for(auto const &piece : scenery.pieces) {
    for(auto const &box : scenery.models[piece.model].boxes) result.push_back(standing(box, piece));
  }
  return result;
}

bool in_solid(world_scenery const &scenery, maths::world_position const &position) {
  return std::ranges::any_of(scenery.pieces, [&](scenery_piece const &piece){
    return std::ranges::any_of(scenery.models[piece.model].boxes, [&](scenery_box const &box){
      auto const [low, high, camera_only]{standing(box, piece)};
      return !camera_only && std::ranges::all_of(std::array{0u, 1u, 2u}, [&](unsigned int const axis){return position[axis] >= low[axis] && position[axis] <= high[axis];});
    });
  });
}

step_path::step_path(maths::world_position const &before, maths::world_position const &after) noexcept : start{before.x, before.y, before.z} {
  for(unsigned int axis{0}; axis != 3; ++axis) {
    travel[axis] = maths::dword(static_cast<int64_t>(after[axis]) - before[axis]);
    reached[axis] = start[axis] + travel[axis];
  }
}

step_path::bounds step_path::frame(solid_box const &box, int64_t const across, int64_t const up) const noexcept {
  // shifted by the multiple of 2^32 that brings the box's middle nearest the step's middle: a box as wide as half the
  // world, as wide as a reader's box goes, is met from either side by any step that is not itself half the world long
  bounds result;
  for(unsigned int axis{0}; axis != 3; ++axis) {
    int64_t const offset{(static_cast<int64_t>(box.low[axis]) + box.high[axis]) / 2 - (start[axis] + travel[axis] / 2)};
    int64_t const shift{maths::dword(offset) - offset};
    int64_t const margin{axis == 2 ? up : across};
    result.low[axis] = box.low[axis] + shift - margin;
    result.high[axis] = box.high[axis] + shift + margin;
  }
  return result;
}

std::optional<path_entry> step_path::entry(point const &low, point const &high) const noexcept {
  std::optional<path_entry> result;
  double enter{-std::numeric_limits<double>::infinity()};
  double leave{std::numeric_limits<double>::infinity()};
  for(unsigned int axis{0}; axis != 3; ++axis) {
    if(travel[axis] == 0) {
      if(start[axis] <= low[axis] || start[axis] >= high[axis]) leave = -1;
      continue;
    }
    double const first{static_cast<double>((travel[axis] > 0 ? low[axis] : high[axis]) - start[axis]) / static_cast<double>(travel[axis])};
    double const last{static_cast<double>((travel[axis] > 0 ? high[axis] : low[axis]) - start[axis]) / static_cast<double>(travel[axis])};
    if(first > enter) {
      enter = first;
      result = path_entry{.time{first}, .axis{axis}, .low_side{travel[axis] > 0}};
    }
    leave = std::min(leave, last);
  }
  if(!(enter < leave && enter >= 0 && enter <= 1)) result.reset();
  return result;
}

bool inside(step_path::point const &position, step_path::point const &low, step_path::point const &high) noexcept {
  for(unsigned int axis{0}; axis != 3; ++axis) {
    if(position[axis] <= low[axis] || position[axis] >= high[axis]) return false;
  }
  return true;
}

std::optional<path_entry> step_path::meets(solid_box const &box, int64_t const across, int64_t const up) const noexcept {
  auto const near{frame(box, across, up)};
  if(!inside(start, near.low, near.high)) return entry(near.low, near.high);
  // already within the clearance: met if the path reaches the box itself, however fast; one inside the box meets none
  auto const solid{frame(box, 0, 0)};
  if(inside(start, solid.low, solid.high)) return std::nullopt;
  return entry(solid.low, solid.high);
}

bool steps_into(std::span<solid_box const> const boxes, maths::world_position const &before, maths::world_position const &after, int32_t const clearance) {
  step_path const path{before, after};
  return std::ranges::any_of(boxes, [&](solid_box const &box){
    if(box.camera_only) return false;
    // into or across the clearance from outside it, or into or across the box itself from within the clearance
    auto const met{path.meets(box, clearance, 0)};
    return met && met->time < 1;
  });
}

} // namespace corncob::resources
