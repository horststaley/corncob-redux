#include "replacement_models.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include "resources/assets.h"
#include "resources/model_text.h"

namespace corncob::resources {

namespace {

std::array<std::string_view, std::to_underlying(model_control::count)> constexpr control_names{"aileron", "elevator", "rudder", "flaps"};
// The furthest a hinged part turns either way at its control's full travel, in degrees.
int constexpr greatest_travel{90};

} // anonymous namespace

std::optional<model_control> named_control(std::string_view const name) noexcept {
  auto const found{std::ranges::find(control_names, name)};
  if(found == control_names.end()) return std::nullopt;
  return static_cast<model_control>(found - control_names.begin());
}

replacement_model parse_replacement_model(std::string_view const text) {
  /// Statements one to a line, in the order they are drawn; docs/replacement-models.md is the format's reference
  replacement_model result;
  bool hinged{false};                                                          // Whether the shapes being read belong to the last part.
  unsigned int hinge_line{0};                                                  // The line that part's hinge is on.
  model_text::for_each_statement(text, "replacement model", "a model", "model", [&](model_text::statement const &statement){
    auto const line{statement.words};
    auto const keyword{line.front()};
    if(keyword == "hinge") {
      if(hinged) throw statement.fail("a hinge starts before the last one's end");
      if(line.size() != 9) throw statement.fail("hinge takes a control, the degrees it turns and the two ends of its line, x y z each");
      auto const control{named_control(line[1])};
      if(!control) throw statement.fail("a control is aileron, elevator, rudder or flaps");
      auto const travel{static_cast<int16_t>(statement.value(2, -greatest_travel, greatest_travel, "the degrees a hinge turns"))};
      if(travel == 0) throw statement.fail("a hinge turns by some degrees, not 0");
      auto end{[&](size_t const first){
        auto coordinate{[&](size_t const index){
          return static_cast<int16_t>(statement.value(index, std::numeric_limits<int16_t>::min(), std::numeric_limits<int16_t>::max(), "a coordinate"));
        }};
        return maths::fixed_vector{coordinate(first), coordinate(first + 1), coordinate(first + 2)};
      }};
      hinged_part const part{
        .control{*control},
        .travel{travel},
        .from{end(3)},
        .to{end(6)},
        .first{result.shapes.size()},
      };
      if(part.from == part.to) throw statement.fail("the two ends of a hinge's line are one point");
      result.parts.push_back(part);
      hinged = true;
      hinge_line = statement.line;
    } else if(keyword == "end") {
      if(line.size() != 1) throw statement.fail("end takes nothing");
      if(!hinged) throw statement.fail("end without a hinge");
      auto &part{result.parts.back()};
      part.count = result.shapes.size() - part.first;
      if(part.count == 0) throw statement.fail("a hinge turns no shapes");
      hinged = false;
    } else if(keyword == "type") {
      if(line.size() != 2) throw statement.fail("type takes one object type number");
      auto const type{static_cast<world::object_type>(statement.value(1, 0, std::to_underlying(world::object_type::count) - 1, "an object type"))};
      if(std::ranges::contains(result.types, type)) throw statement.fail("the type is named twice");
      result.types.push_back(type);
    } else if(keyword == "replaces") {
      if(line.size() != 2) throw statement.fail("replaces takes one original model address");
      auto const address{static_cast<model_address>(statement.value(1, 1, std::numeric_limits<model_address>::max(), "an original model address"))};
      if(std::ranges::contains(result.replaces, address)) throw statement.fail("the original model is named twice");
      result.replaces.push_back(address);
    } else if(!model_text::read_shape(statement, result.shapes)) {
      throw statement.fail(std::format("unknown statement \"{}\"", keyword));
    }
  });
  if(hinged) throw std::invalid_argument{std::format("replacement model line {}: hinge has no end", hinge_line)};
  if(result.types.empty()) throw std::invalid_argument{"replacement model names no object type"};
  if(result.replaces.empty()) throw std::invalid_argument{"replacement model names no original model it replaces"};
  if(result.shapes.empty()) throw std::invalid_argument{"replacement model has no shapes"};
  result.bounds = shape_bounds(result.shapes);
  return result;
}

std::vector<primitive> posed_shapes(replacement_model const &model, control_positions const &positions) {
  /// Each part's points turned about its hinge line by its travel times its control's position, the rest left as written
  std::vector<primitive> result{model.shapes};
  for(auto const &part : model.parts) {
    double const position{std::clamp(positions[std::to_underlying(part.control)], -1.0, 1.0)};
    if(position == 0) continue;
    double const angle{position * part.travel * std::numbers::pi / 180};
    vec3<double> const origin{part.from};
    auto const axis{(vec3<double>{part.to} - origin).normalise_copy()};
    double const cosine{std::cos(angle)};
    double const sine{std::sin(angle)};
    auto turn{[&](maths::fixed_vector &point){
      // Rodrigues' rotation of the point's offset from the line's first end.
      auto const offset{vec3<double>{point} - origin};
      auto const turned{origin + offset * cosine + axis.cross(offset) * sine + axis * (axis.dot(offset) * (1 - cosine))};
      for(unsigned int i{0}; i != 3; ++i) {
        point[i] = static_cast<int16_t>(std::clamp<long>(std::lround(turned[i]), std::numeric_limits<int16_t>::min(), std::numeric_limits<int16_t>::max()));
      }
    }};
    for(size_t index{part.first}; index != part.first + part.count; ++index) {
      std::visit([&](auto &shape){
        using shape_type = std::remove_cvref_t<decltype(shape)>;
        if constexpr(std::is_same_v<shape_type, polygon>) {
          for(auto &point : shape.vertices) turn(point);
        } else if constexpr(std::is_same_v<shape_type, wireframe>) {
          for(auto &line : shape.lines) {
            for(auto &point : line.vertices) turn(point);
          }
        } else if constexpr(std::is_same_v<shape_type, point_cloud>) {
          for(auto &point : shape.points) turn(point.position);
        } else {
          for(auto &disc : shape.discs) turn(disc.position);
        }
      }, result[index]);
    }
  }
  return result;
}

replacement_bank::replacement_bank(std::vector<replacement_model> value) :
  models{std::move(value)} {
  for(size_t i{0}; i != models.size(); ++i) {
    auto const &model{models[i]};
    if(model.types.empty() || model.replaces.empty() || model.shapes.empty()) throw std::invalid_argument{"replacement model is incomplete"};
    for(size_t j{0}; j != i; ++j) {
      bool const shared_type{std::ranges::any_of(model.types, [&](auto const type){return std::ranges::contains(models[j].types, type);})};
      bool const shared_original{std::ranges::any_of(model.replaces, [&](auto const address){return std::ranges::contains(models[j].replaces, address);})};
      if(shared_type && shared_original) throw std::invalid_argument{"two replacement models stand in for the same original model of one type"};
    }
  }
}

replacement_model const *replacement_bank::find(world::object_type const type, model_address const original) const noexcept {
  /// A stage of an object, such as damage or a wreck, that no replacement names keeps its original model
  for(auto const &model : models) {
    if(std::ranges::contains(model.types, type) && std::ranges::contains(model.replaces, original)) return &model;
  }
  return nullptr;
}

replacement_bank const &embedded_replacements() {
  static replacement_bank const bank{[]{
    std::vector<replacement_model> models;
    for(auto const asset : {control_tower_model_asset(), aircraft_model_asset(), generator_orb_model_asset(), radar_dish_model_asset(),
                            radar_base_model_asset(), platform_model_asset(), survey_marker_model_asset(), tower_doorway_model_asset(),
                            experimental_aircraft_model_asset(), rescue_van_model_asset()}) {
      models.push_back(parse_replacement_model({reinterpret_cast<char const*>(asset.data()), asset.size()}));
    }
    return replacement_bank{std::move(models)};
  }()};
  return bank;
}

} // namespace corncob::resources
