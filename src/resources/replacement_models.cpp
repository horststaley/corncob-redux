#include "replacement_models.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include "resources/assets.h"
#include "resources/model_text.h"

namespace corncob::resources {

replacement_model parse_replacement_model(std::string_view const text) {
  /// Statements one to a line, in the order they are drawn; docs/replacement-models.md is the format's reference
  replacement_model result;
  bool started{false};
  unsigned int line_number{0};
  size_t position{0};
  while(position <= text.size()) {
    auto const end{std::min(text.find('\n', position), text.size())};
    auto const line{model_text::words(text.substr(position, end - position))};
    position = end + 1;
    ++line_number;
    if(line.empty()) continue;
    model_text::statement const statement{
      .words{line},
      .source{"replacement model"},
      .line{line_number},
    };
    auto const keyword{line.front()};
    if(!started) {
      if(keyword != "model" || line.size() != 2 || line[1] != "1") throw statement.fail("a model starts with \"model 1\"");
      started = true;
      continue;
    }
    if(keyword == "type") {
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
