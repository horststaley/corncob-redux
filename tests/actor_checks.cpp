#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <variant>
#include "game/actors.h"
#include "resources/actor_tables.h"
#include "resources/assets.h"
#include "tests/reference_reader.h"

namespace {

std::array<uint8_t, 74> record(corncob::tests::reference_reader &input) {
  /// Native actor layout stays in the fixture decoder, separate from the C++ ownership model
  std::array<uint8_t, 74> result;
  for(auto &byte : result) byte = input.byte();
  return result;
}
uint16_t word(std::array<uint8_t, 74> const &data, unsigned int const offset) {
  /// Read original little-endian words without alignment or aliasing assumptions
  return static_cast<uint16_t>(data[offset] | (data[offset + 1] << 8));
}
void quality_colour_checks(corncob::resources::geometry_bank &geometry) {
  /// KLA sites, AAA sites and aliens draw their models in the colour their quality's table gives, as their handlers set
  namespace resources = corncob::resources;
  using enum corncob::world::object_type;
  for(auto const type : {kla_site, aaa_site, alien}) {
    for(unsigned int quality{0}; quality != 8; ++quality) {
      corncob::world::placed_object object;
      object.type = type;
      object.flags = static_cast<uint16_t>(quality << 12);
      geometry.prepare_colours(object, 0, 0, 0, false);
      unsigned int const wanted{type == kla_site ? resources::kla_site_qualities[quality].colour
        : type == aaa_site ? resources::aaa_qualities[quality].colour : resources::alien_qualities[quality].colour};
      bool drawn{false};
      for(unsigned int octant{0}; octant != 8; ++octant) {
        for(auto const &command : geometry.commands(geometry.definition(type).models.near, octant)) {
          auto const in_quality_colour{[&](resources::colour_reference const colour){
            drawn = drawn || ((colour >> 8) != 0 && geometry.colour(colour) == wanted);
          }};
          std::visit([&](auto const &shape){
            using shape_type = std::decay_t<decltype(shape)>;
            if constexpr(std::is_same_v<shape_type, resources::polygon>) {
              in_quality_colour(shape.colour);
            } else if constexpr(std::is_same_v<shape_type, resources::wireframe>) {
              for(auto const &line : shape.lines) in_quality_colour(line.colour);
            } else if constexpr(std::is_same_v<shape_type, resources::point_cloud>) {
              for(auto const &point : shape.points) in_quality_colour(point.colour);
            } else {
              for(auto const &disc : shape.discs) in_quality_colour(disc.colour);
            }
          }, geometry.drawing(command.primitive_index));
        }
      }
      if(!drawn) {
        throw std::runtime_error{"type " + std::to_string(std::to_underlying(type)) + " quality " + std::to_string(quality)
          + " draws no face in its quality colour " + std::to_string(wanted)};
      }
    }
  }
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  /// Exercise the live KLA actor handler with original native reference steering passes and the colours they leave
  if(argc != 2) throw std::invalid_argument{"actor_checks requires a fixture path"};
  corncob::tests::reference_reader input{argv[1], "CORNACT2"};
  auto const cases{input.dword()};
  corncob::resources::geometry_bank geometry{corncob::resources::engine_data_asset()};
  quality_colour_checks(geometry);
  unsigned int flashes{0};
  for(unsigned int i{0}; i != cases; ++i) {
    auto const initial{record(input)};
    corncob::maths::world_position const target{input.signed_dword(), input.signed_dword(), input.signed_dword()};
    corncob::flight::time_step const step{
      .elapsed{input.signed_word()},
      .normal{5},
    };
    uint16_t const clock{input.word()};
    auto const expected{record(input)};
    uint8_t const expected_colour{input.byte()};
    corncob::world::theatre theatre;
    corncob::game::combat weapons{geometry, theatre};
    corncob::game::actors actors{geometry, theatre, weapons};
    auto const index{*weapons.spawn(corncob::world::object_type::kla, {0, 0, 0})};
    auto &object{theatre.objects[index]};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      object.position[axis] = std::bit_cast<int32_t>(static_cast<uint32_t>(word(initial, axis * 4)) | (static_cast<uint32_t>(word(initial, axis * 4 + 2)) << 16));
      object.velocity[axis] = corncob::maths::word(word(initial, 46 + axis * 2));
    }
    object.attitude = {
      .heading{word(initial, 12)},
      .pitch{word(initial, 14)},
      .roll{word(initial, 16)},
    };
    object.flags = word(initial, 24);
    object.timer = word(initial, 52);
    object.motion.dispersion = corncob::maths::word(word(initial, 60));
    object.motion.drag_divisor = corncob::maths::word(word(initial, 62));
    object.motion.gravity = corncob::maths::word(word(initial, 64));
    corncob::maths::fixed_vector const velocity{0, 0, 0};
    actors.advance({target, target, velocity, false, 0}, step);
    std::array<uint16_t, 9> const actual{object.attitude.heading, object.attitude.pitch, object.attitude.roll,
      static_cast<uint16_t>(object.velocity.x), static_cast<uint16_t>(object.velocity.y), static_cast<uint16_t>(object.velocity.z),
      static_cast<uint16_t>(object.motion.dispersion), static_cast<uint16_t>(object.motion.drag_divisor), static_cast<uint16_t>(object.motion.gravity)};
    std::array<unsigned int, 9> constexpr fields{12, 14, 16, 46, 48, 50, 60, 62, 64};
    for(unsigned int field{0}; field != fields.size(); ++field) {
      auto const wanted{word(expected, fields[field])};
      if(actual[field] != wanted) {
        throw std::runtime_error{"native KLA case " + std::to_string(i) + " field " + std::to_string(fields[field])
          + ": expected " + std::to_string(wanted) + ", got " + std::to_string(actual[field])};
      }
    }
    // The model is drawn with the colour the pass leaves: its quality's, or its lock colour while it flashes.
    geometry.prepare_colours(object, 0, clock, 0, false);
    if(geometry.colour(0x2dc9) != expected_colour) {
      throw std::runtime_error{"native KLA case " + std::to_string(i) + " colour: expected " + std::to_string(expected_colour)
        + ", got " + std::to_string(geometry.colour(0x2dc9))};
    }
    if(geometry.colour(0x2dc9) != corncob::resources::kla_qualities[object.quality()].colour) ++flashes;
  }
  if(flashes == 0) throw std::runtime_error{"no native KLA case flashed its lock colour"};
  std::cout << cases << " native KLA steering passes and model colours match, " << flashes << " flashing;"
    " KLA sites, AAA sites and aliens draw their quality colours" << std::endl;
  return EXIT_SUCCESS;
}
