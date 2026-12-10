#include "replacement_models.h"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include "resources/assets.h"

namespace corncob::resources {

namespace {

// One line's words, without its comment.
std::vector<std::string_view> words(std::string_view line) {
  line = line.substr(0, line.find('#'));
  std::vector<std::string_view> result;
  while(!line.empty()) {
    auto const start{line.find_first_not_of(" \t\r")};
    if(start == std::string_view::npos) break;
    line.remove_prefix(start);
    auto const end{std::min(line.find_first_of(" \t\r"), line.size())};
    result.push_back(line.substr(0, end));
    line.remove_prefix(end);
  }
  return result;
}

// A whole number in decimal, or in hexadecimal after 0x.
std::optional<int64_t> number(std::string_view word) {
  int base{10};
  bool negative{false};
  if(word.starts_with('-')) {
    negative = true;
    word.remove_prefix(1);
  }
  if(word.starts_with("0x") || word.starts_with("0X")) {
    base = 16;
    word.remove_prefix(2);
  }
  if(word.empty()) return std::nullopt;
  uint32_t value{0};
  auto const [end, error]{std::from_chars(word.data(), word.data() + word.size(), value, base)};
  if(error != std::errc{} || end != word.data() + word.size()) return std::nullopt;
  return negative ? -static_cast<int64_t>(value) : static_cast<int64_t>(value);
}

} // anonymous namespace

replacement_model parse_replacement_model(std::string_view const text) {
  /// Statements one to a line, in the order they are drawn; docs/replacement-models.md is the format's reference
  replacement_model result;
  bool started{false};
  unsigned int line_number{0};
  size_t position{0};
  while(position <= text.size()) {
    auto const end{std::min(text.find('\n', position), text.size())};
    auto const line{words(text.substr(position, end - position))};
    position = end + 1;
    ++line_number;
    if(line.empty()) continue;
    auto fail{[&](std::string_view const problem)->std::invalid_argument {
      return std::invalid_argument{std::format("replacement model line {}: {}", line_number, problem)};
    }};
    auto value{[&](size_t const index, int64_t const minimum, int64_t const maximum, std::string_view const what){
      auto const parsed{number(line[index])};
      if(!parsed || *parsed < minimum || *parsed > maximum) throw fail(std::format("{} must be a whole number from {} to {}", what, minimum, maximum));
      return *parsed;
    }};
    auto const keyword{line.front()};
    if(!started) {
      if(keyword != "model" || line.size() != 2 || line[1] != "1") throw fail("a model starts with \"model 1\"");
      started = true;
      continue;
    }
    auto colour{[&]{
      if(line.size() < 2) throw fail("a shape needs a colour");
      auto const parsed{number(line[1])};
      if(!parsed || *parsed < 0 || *parsed > std::numeric_limits<colour_reference>::max()) throw fail("a colour is 0 to 255, or an original colour variable from 0x100 to 0xffff");
      return static_cast<colour_reference>(*parsed);
    }};
    // Corners from word `first` on, three numbers each.
    auto corners{[&](size_t const first, size_t const minimum){
      if(line.size() < first || (line.size() - first) % 3 != 0) throw fail("corners take three numbers each, x y z");
      if((line.size() - first) / 3 < minimum) throw fail(std::format("{} needs at least {} corners", keyword, minimum));
      std::vector<maths::fixed_vector> points;
      for(size_t i{first}; i != line.size(); i += 3) {
        auto coordinate{[&](size_t const index){
          return static_cast<int16_t>(value(index, std::numeric_limits<int16_t>::min(), std::numeric_limits<int16_t>::max(), "a coordinate"));
        }};
        points.push_back({coordinate(i), coordinate(i + 1), coordinate(i + 2)});
      }
      return points;
    }};
    if(keyword == "type") {
      if(line.size() != 2) throw fail("type takes one object type number");
      auto const type{static_cast<world::object_type>(value(1, 0, std::to_underlying(world::object_type::count) - 1, "an object type"))};
      if(std::ranges::contains(result.types, type)) throw fail("the type is named twice");
      result.types.push_back(type);
    } else if(keyword == "replaces") {
      if(line.size() != 2) throw fail("replaces takes one original model address");
      auto const address{static_cast<model_address>(value(1, 1, std::numeric_limits<model_address>::max(), "an original model address"))};
      if(std::ranges::contains(result.replaces, address)) throw fail("the original model is named twice");
      result.replaces.push_back(address);
    } else if(keyword == "polygon") {
      auto const shade{colour()};
      result.shapes.emplace_back(polygon{.vertices{corners(2, 3)}, .colour{shade}});
    } else if(keyword == "line") {
      auto const shade{colour()};
      result.shapes.emplace_back(wireframe{.lines{polyline{.vertices{corners(2, 2)}, .colour{shade}}}});
    } else if(keyword == "point") {
      auto const shade{colour()};
      if(line.size() != 5) throw fail("point takes a colour and one corner, x y z");
      result.shapes.emplace_back(point_cloud{.points{coloured_point{.position{maths::fixed_vector{corners(2, 1).front()}}, .colour{shade}}}});
    } else if(keyword == "disc") {
      auto const shade{colour()};
      if(line.size() != 6) throw fail("disc takes a colour, a diameter and its centre, x y z");
      auto const diameter{static_cast<uint16_t>(value(2, 1, std::numeric_limits<uint16_t>::max(), "a diameter"))};
      result.shapes.emplace_back(disc_cloud{.discs{coloured_disc{.position{maths::fixed_vector{corners(3, 1).front()}}, .diameter{diameter}, .colour{shade}}}});
    } else {
      throw fail(std::format("unknown statement \"{}\"", keyword));
    }
  }
  if(!started) throw std::invalid_argument{"replacement model is empty"};
  if(result.types.empty()) throw std::invalid_argument{"replacement model names no object type"};
  if(result.replaces.empty()) throw std::invalid_argument{"replacement model names no original model it replaces"};
  if(result.shapes.empty()) throw std::invalid_argument{"replacement model has no shapes"};
  result.bounds = shape_bounds(result.shapes);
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
    std::vector<std::span<uint8_t const>> assets{
      control_tower_model_asset(), aircraft_model_asset(), runway_end_model_asset(), runway_end_1_model_asset(),
      generator_orb_model_asset(), radar_dish_model_asset(), radar_base_model_asset(), platform_model_asset(),
      survey_marker_model_asset(), tower_doorway_model_asset(), experimental_aircraft_model_asset(), rescue_van_model_asset()};
    // GEN-74 prototype, for CI's mock captures alone until the owner chooses a direction: A rebuilds the models that drift on
    // the original's silhouette and palette and keeps the original runway ends; B keeps the aircraft, the radar, the orb and
    // the van; C keeps the aircraft alone.
    char const *const direction{std::getenv("CORNCOB_GEN74_DIRECTION")};
    std::string_view const chosen{direction ? direction : ""};
    if(chosen == "A") {
      assets = {faithful_control_tower_model_asset(), aircraft_model_asset(), generator_orb_model_asset(), radar_dish_model_asset(),
                radar_base_model_asset(), faithful_platform_model_asset(), faithful_survey_marker_model_asset(),
                faithful_tower_doorway_model_asset(), experimental_aircraft_model_asset(), faithful_rescue_van_model_asset()};
    } else if(chosen == "B") {
      assets = {aircraft_model_asset(), generator_orb_model_asset(), radar_dish_model_asset(), radar_base_model_asset(),
                experimental_aircraft_model_asset(), rescue_van_model_asset()};
    } else if(chosen == "C") {
      assets = {aircraft_model_asset(), experimental_aircraft_model_asset()};
    }
    std::vector<replacement_model> models;
    for(auto const asset : assets) models.push_back(parse_replacement_model({reinterpret_cast<char const*>(asset.data()), asset.size()}));
    return replacement_bank{std::move(models)};
  }()};
  return bank;
}

} // namespace corncob::resources
