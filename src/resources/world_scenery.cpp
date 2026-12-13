#include "world_scenery.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>
#include "resources/model_text.h"

namespace corncob::resources {

namespace {

double shape_reach(std::vector<primitive> const &shapes) {
  /// The furthest any corner, point or disc's edge lies from the model's origin, unclamped, for the draw distance
  double result{0};
  auto cover{[&result](maths::fixed_vector const &point, double const radius){
    result = std::max(result, std::hypot(static_cast<double>(point.x), static_cast<double>(point.y), static_cast<double>(point.z)) + radius);
  }};
  for(auto const &shape : shapes) {
    std::visit([&](auto const &drawn){
      using shape_type = std::decay_t<decltype(drawn)>;
      if constexpr(std::is_same_v<shape_type, polygon>) {
        for(auto const &vertex : drawn.vertices) cover(vertex, 0);
      } else if constexpr(std::is_same_v<shape_type, wireframe>) {
        for(auto const &line : drawn.lines) {
          for(auto const &vertex : line.vertices) cover(vertex, 0);
        }
      } else if constexpr(std::is_same_v<shape_type, point_cloud>) {
        for(auto const &point : drawn.points) cover(point.position, 0);
      } else {
        for(auto const &disc : drawn.discs) cover(disc.position, (disc.diameter + 1) / 2);
      }
    }, shape);
  }
  return result;
}

} // anonymous namespace

world_scenery parse_world_scenery(std::string_view const text) {
  /// Statements one to a line: palette colours, then models, each followed by its shapes, and the pieces that place them
  world_scenery result;
  bool started{false};
  std::optional<size_t> open_model;                                            // the model that shape statements add to
  unsigned int open_model_line{0};
  unsigned int line_number{0};
  size_t position{0};
  auto finish_model{[&]{
    if(!open_model) return;
    auto &model{result.models[*open_model]};
    if(model.shapes.empty()) throw std::invalid_argument{std::format("scenery line {}: model \"{}\" has no shapes", open_model_line, model.name)};
    model.reach = shape_reach(model.shapes);
  }};
  while(position <= text.size()) {
    auto const end{std::min(text.find('\n', position), text.size())};
    auto const line{model_text::words(text.substr(position, end - position))};
    position = end + 1;
    ++line_number;
    if(line.empty()) continue;
    model_text::statement const statement{
      .words{line},
      .source{"scenery"},
      .line{line_number},
    };
    auto const keyword{line.front()};
    if(!started) {
      if(keyword != "scenery" || line.size() != 2 || line[1] != "1") throw statement.fail("scenery starts with \"scenery 1\"");
      started = true;
      continue;
    }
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
      open_model_line = line_number;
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
      result.pieces.push_back({
        .model{static_cast<unsigned int>(model - result.models.begin())},
        .position{coordinate(2), coordinate(3), coordinate(4)},
        .attitude{.heading{static_cast<maths::angle>(std::lround(static_cast<double>(degrees) * 65536.0 / 360.0))}},
      });
    } else {
      std::vector<primitive> stray;
      if(!model_text::read_shape(statement, open_model ? result.models[*open_model].shapes : stray)) {
        throw statement.fail(std::format("unknown statement \"{}\"", keyword));
      }
      if(!open_model) throw statement.fail("a shape follows the model it belongs to");
      // the original's colour variables are set as each object is drawn, so scenery, drawn before the objects, takes none
      if(*model_text::number(line[1]) > 255) throw statement.fail("scenery's colours are 0 to 255, never a colour variable");
    }
  }
  if(!started) throw std::invalid_argument{"scenery is empty"};
  finish_model();
  return result;
}

} // namespace corncob::resources
