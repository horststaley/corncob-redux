#include "world_scenery.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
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

} // anonymous namespace

world_scenery parse_world_scenery(std::string_view const text) {
  /// Statements one to a line: palette colours, then models, each followed by its shapes, and the pieces that place them
  world_scenery result;
  std::optional<size_t> open_model;                                            // the model that shape statements add to
  unsigned int open_model_line{0};
  auto finish_model{[&]{
    if(!open_model) return;
    auto &model{result.models[*open_model]};
    if(model.shapes.empty() && model.boxes.empty()) {
      throw std::invalid_argument{std::format("scenery line {}: model \"{}\" has no shapes or boxes", open_model_line, model.name)};
    }
    model.reach = shape_reach(model.shapes);
  }};
  model_text::for_each_statement(text, "scenery", "scenery", "scenery", [&](model_text::statement const &statement){
    auto const line{statement.words};
    auto const keyword{line.front()};
    auto named{[&](std::string_view const name){
      return std::ranges::find(result.models, name, &scenery_model::name);
    }};
    if(keyword == "colour") {
      if(line.size() != 5) throw statement.fail("colour takes a palette colour and its red, green and blue, 0 to 63 each");
      auto const index{static_cast<size_t>(statement.value(1, 0, 15, "a palette colour"))};
      if(index == 2 || index == 11) throw statement.fail("colours 2 and 11 are each tile's own ground and sky");
      if(result.colours[index]) throw statement.fail("the colour is set twice");
      std::array<uint8_t, 3> value{0, 0, 0};
      for(size_t channel{0}; channel != 3; ++channel) value[channel] = static_cast<uint8_t>(statement.value(2 + channel, 0, 63, "a colour's channel"));
      result.colours[index] = value;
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
      auto coordinate{[&](size_t const index){
        return static_cast<int32_t>(statement.value(index, std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max(), "a position"));
      }};
      auto const degrees{statement.value(5, -360, 360, "a heading in degrees")};
      // a box keeps its sides along the world's axes, as the original's collision boxes do
      if(!model->boxes.empty() && degrees % 90 != 0) throw statement.fail("a model with boxes turns by whole quarter turns alone");
      result.pieces.push_back({
        .model{static_cast<unsigned int>(model - result.models.begin())},
        .position{coordinate(2), coordinate(3), coordinate(4)},
        .attitude{.heading{static_cast<maths::angle>(std::lround(static_cast<double>(degrees) * 65536.0 / 360.0))}},
      });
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
      if(!far->boxes.empty()) throw statement.fail("a far model has no boxes");
      model.far_model = static_cast<unsigned int>(far - result.models.begin());
      model.far_distance = static_cast<double>(statement.value(2, 1, 1 << 30, "a distance in world units"));
    } else if(keyword == "solid" || keyword == "camera_block") {
      if(line.size() != 7) throw statement.fail(std::format("{} takes its lowest corner x y z and its highest", keyword));
      if(!open_model) throw statement.fail("a box follows the model it belongs to");
      scenery_box box{.camera_only{keyword == "camera_block"}};
      for(size_t axis{0}; axis != 3; ++axis) {
        // boxes are never drawn, so they may reach further than a shape, as far as a world's coordinates go
        box.low[axis] = static_cast<int32_t>(statement.value(1 + axis, -(1 << 30), 1 << 30, "a box's corner"));
        box.high[axis] = static_cast<int32_t>(statement.value(4 + axis, -(1 << 30), 1 << 30, "a box's corner"));
        if(box.low[axis] >= box.high[axis]) throw statement.fail("a box's highest corner is above its lowest on every axis");
      }
      result.models[*open_model].boxes.push_back(box);
    } else if(!model_text::is_shape(keyword)) {
      throw statement.fail(std::format("unknown statement \"{}\"", keyword));
    } else if(!open_model) {
      throw statement.fail("a shape follows the model it belongs to");
    } else {
      model_text::read_shape(statement, result.models[*open_model].shapes);
      // the original's colour variables are set as each object is drawn, so scenery, drawn before the objects, takes none
      if(*model_text::number(line[1]) > 255) throw statement.fail("scenery's colours are 0 to 255, never a colour variable");
    }
  });
  finish_model();
  return result;
}

std::vector<solid_box> solid_boxes(world_scenery const &scenery) {
  /// Model units are two world units; a quarter turn takes x to y and y to minus x, as the renderer turns a piece
  std::vector<solid_box> result;
  for(auto const &piece : scenery.pieces) {
    auto const quarters{static_cast<unsigned int>((static_cast<uint16_t>(piece.attitude.heading) + 8192u) / 16384u % 4)};
    for(auto const &box : scenery.models[piece.model].boxes) {
      auto turned{[&](int64_t const x, int64_t const y){
        switch(quarters) {
        case 1: return std::pair{-y, x};
        case 2: return std::pair{-x, -y};
        case 3: return std::pair{y, -x};
        default: return std::pair{x, y};
        }
      }};
      auto const [ax, ay]{turned(box.low.x, box.low.y)};
      auto const [bx, by]{turned(box.high.x, box.high.y)};
      auto world{[&](unsigned int const axis, int64_t const offset){
        return static_cast<int32_t>(std::clamp<int64_t>(piece.position[axis] + 2 * offset, std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()));
      }};
      result.push_back({
        .low{world(0, std::min(ax, bx)), world(1, std::min(ay, by)), world(2, box.low.z)},
        .high{world(0, std::max(ax, bx)), world(1, std::max(ay, by)), world(2, box.high.z)},
        .camera_only{box.camera_only},
      });
    }
  }
  return result;
}

bool steps_into(std::span<solid_box const> const boxes, maths::world_position const &before, maths::world_position const &after, int32_t const clearance) {
  // the step from where it began, its travel wrapped as the game's arithmetic wraps it at the ends of the world, and each
  // box taken into that frame, so that a step across those ends is the short step it is
  std::array<int64_t, 3> const start{before.x, before.y, before.z};
  std::array<int64_t, 3> travel{};
  std::array<int64_t, 3> reached{};
  for(unsigned int axis{0}; axis != 3; ++axis) {
    travel[axis] = maths::dword(static_cast<int64_t>(after[axis]) - before[axis]);
    reached[axis] = start[axis] + travel[axis];
  }
  return std::ranges::any_of(boxes, [&](solid_box const &box){
    if(box.camera_only) return false;
    std::array<int64_t, 3> low{};
    std::array<int64_t, 3> high{};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      int64_t const offset{static_cast<int64_t>(box.low[axis]) - start[axis]};
      int64_t const shift{maths::dword(offset) - offset};
      low[axis] = box.low[axis] + shift;
      high[axis] = box.high[axis] + shift;
    }
    auto within{[&](std::array<int64_t, 3> const &position, int64_t const margin){
      for(unsigned int axis{0}; axis != 3; ++axis) {
        int64_t const across{axis == 2 ? 0 : margin};
        if(position[axis] <= low[axis] - across || position[axis] >= high[axis] + across) return false;
      }
      return true;
    }};
    auto crosses{[&]{
      // the step's path meets the box, ending in it or cutting across a corner of it
      double enter{0};
      double leave{1};
      for(unsigned int axis{0}; axis != 3; ++axis) {
        if(travel[axis] == 0) {
          if(start[axis] <= low[axis] || start[axis] >= high[axis]) return false;
          continue;
        }
        double const first{static_cast<double>(low[axis] - start[axis]) / static_cast<double>(travel[axis])};
        double const last{static_cast<double>(high[axis] - start[axis]) / static_cast<double>(travel[axis])};
        enter = std::max(enter, std::min(first, last));
        leave = std::min(leave, std::max(first, last));
      }
      return enter < leave;
    }};
    // into the clearance from outside it, or into or across the box itself from outside the box, as from within the clearance
    return (within(reached, clearance) && !within(start, clearance)) || (!within(start, 0) && crosses());
  });
}

} // namespace corncob::resources
