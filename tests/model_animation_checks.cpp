#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include "resources/assets.h"
#include "resources/binary_reader.h"
#include "resources/geometry_bank.h"

namespace {

void check_reaches() {
  /// No animation takes a shape of a model farther from its origin than the bank says it can reach
  namespace resources = corncob::resources;
  namespace world = corncob::world;
  resources::geometry_bank bank{resources::engine_data_asset()};
  auto farthest{[&](resources::model_address const address){
    double result{0};
    for(unsigned int octant{0}; octant != 8; ++octant) {
      for(auto const &command : bank.commands(address, octant)) {
        resources::for_each_extent(bank.drawing(command.primitive_index), [&](corncob::maths::fixed_vector const &point, int const radius){
          result = std::max(result, std::sqrt(vec3<double>{point}.length_sq()) + radius);
        });
      }
    }
    return result;
  }};
  struct measured {
    double reach;
    double least;
    double most;
  };
  std::map<resources::model_address, measured> models;
  for(unsigned int type{0}; type != std::to_underlying(world::object_type::count); ++type) {
    auto const &levels{bank.definition(static_cast<world::object_type>(type)).models};
    for(auto const address : {levels.near, levels.middle, levels.far}) {
      if(address != 0) models.try_emplace(address, bank.reach(address), farthest(address), farthest(address));
    }
  }
  auto particles{bank.initial_particles()};
  corncob::maths::random_source random{2949243};
  for(unsigned int frame{0}; frame != 512; ++frame) {
    bank.animate(frame);
    particles.advance(random);
    bank.animate_particles(particles);
    for(auto &[address, model] : models) {
      model.least = std::min(model.least, farthest(address));
      model.most = std::max(model.most, farthest(address));
    }
  }
  unsigned int still{0};
  unsigned int drifting{0};
  unsigned int pulsing{0};
  for(auto const &[address, model] : models) {
    auto fail{[&](std::string const &what){throw std::runtime_error{"model " + std::to_string(address) + " " + what + ": " + std::to_string(model.reach) + ", measured " + std::to_string(model.least) + " to " + std::to_string(model.most)};}};
    if(model.most > model.reach) fail("reaches farther than the bank says");
    if(std::isinf(model.reach)) {
      // the four wire forcefields, and the saucer, whose pulsing discs are within its rim
      ++pulsing;
    } else if(model.least == model.most) {
      if(model.reach != model.most) fail("is still, but its reach isn't its own");
      ++still;
    } else {
      // within 16 bits, so that no coordinate wraps round, and not much farther than chance takes it
      if(model.reach > 32'767 || model.reach > model.most * 1.25) fail("doesn't reach so far");
      ++drifting;
    }
  }
  std::cout << still << " models are still, " << drifting << " drift within their reach and " << pulsing << " pulse" << std::endl;
  if(still == 0 || drifting == 0 || pulsing != 5) throw std::runtime_error{"a kind of model is missing"};
}

} // namespace

int main(int const argc, char const *const argv[]) {
  /// Compare the entire changed wire geometry and collision bounds with unchanged original frame updates
  if(argc != 2) throw std::invalid_argument{"model animation fixture required"};
  std::ifstream file{argv[1], std::ios::binary};
  std::vector<uint8_t> raw{std::istreambuf_iterator<char>{file}, {}};
  corncob::resources::binary_reader const data{raw};
  if(raw.size() != 80'908 || std::string{raw.begin(), raw.begin() + 8} != "CORNPUL1") throw std::runtime_error{"invalid animation fixture"};
  namespace resources = corncob::resources;
  namespace world = corncob::world;
  resources::geometry_bank bank{resources::engine_data_asset()};
  unsigned int offset{12};
  auto expect{[&](int16_t const value){
    if(value != data.signed_word(offset)) throw std::runtime_error{"native animated model mismatch at byte " + std::to_string(offset)};
    offset += 2;
  }};
  for(unsigned int i{0}; i != 512; ++i) {
    auto const frame{data.dword(offset)};
    offset += 4;
    auto const pulse{resources::model_animation::at(frame)};
    expect(pulse.wide_wall);
    expect(pulse.small_wall);
    expect(pulse.square_wall);
    expect(static_cast<int16_t>(pulse.upper_saucer));
    expect(static_cast<int16_t>(pulse.lower_saucer));
    bank.animate(frame);
    for(auto const kind : {world::object_type::wire_forcefield_z1, world::object_type::wire_forcefield_x, world::object_type::wire_forcefield_y, world::object_type::wire_forcefield_z}) {
      auto const extents{bank.collision_extents(kind, frame)};
      for(unsigned int axis{0}; axis != 3; ++axis) expect(extents[axis]);
      auto const commands{bank.commands(bank.definition(kind).models.near, 0)};
      auto const &line{std::get<resources::wireframe>(bank.drawing(commands.front().primitive_index)).lines.front()};
      for(auto const &vertex : line.vertices) {
        for(unsigned int axis{0}; axis != 3; ++axis) expect(vertex[axis]);
      }
    }
    unsigned int discs{0};
    for(auto const &command : bank.commands(bank.definition(world::object_type::saucer).models.near, 0)) {
      if(auto const *cloud{std::get_if<resources::disc_cloud>(&bank.drawing(command.primitive_index))}) {
        for(auto const &disc : cloud->discs) {
          auto const diameter{disc.position.z > 0 ? pulse.upper_saucer : pulse.lower_saucer};
          if(disc.diameter != diameter) throw std::runtime_error{"saucer disc mismatch z=" + std::to_string(disc.position.z) + " actual=" + std::to_string(disc.diameter) + " expected=" + std::to_string(diameter)};
          ++discs;
        }
      }
    }
    if(discs != 2) throw std::runtime_error{"saucer lost a pulsing disc"};
  }
  check_reaches();
  std::cout << "512 original wire-forcefield and saucer geometry/collision passes match" << std::endl;
  return EXIT_SUCCESS;
}
