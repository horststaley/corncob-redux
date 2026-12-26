#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include "game/front_end.h"
#include "graphics/scene.h"
#include "platform/storage.h"
#include "resources/airfield_survey.h"
#include "resources/assets.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"

namespace {

void require(bool const condition, char const *const message) {
  if(!condition) throw std::runtime_error{message};
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"expansion_checks requires its dedicated scratch directory"};
  std::filesystem::path const scratch{argv[1]};
  if(scratch.filename() != "expansion-checks") throw std::invalid_argument{"unsafe expansion test directory"};
  std::filesystem::remove_all(scratch);
  namespace game = corncob::game;
  namespace world = corncob::world;
  namespace resources = corncob::resources;
  using enum game::interface_command;
  resources::collection const assets{resources::front_end_asset()};
  resources::collection const expansion{resources::other_worlds_asset(), &assets};
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  unsigned int worlds{0};
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      auto original{world::load_theatre(definition.name)};
      require(original.expansion == (definition.campaign == world::campaign_id::other_worlds), "world lost its edition");
      require(!original.objects.empty(), "world has no decoded scenery");
      auto const encoded{world::encode_theatre(original)};
      auto const decoded{world::decode_theatre(encoded)};
      require(decoded.objects.size() == original.objects.size(), "world did not survive native encoding");
      for(unsigned int field{0}; field != world::airfield_count; ++field) {
        auto copy{world::theatre{original}};
        world::select_airfield(copy, field);
        auto flight{std::make_unique<game::session>(geometry, std::move(copy))};
        auto renderer{std::make_unique<corncob::graphics::scene_renderer>(geometry, cockpit)};
        renderer->initialise(flight->camera().position, flight->random_stream());
        corncob::render::framebuffer frame;
        for(unsigned int step{0}; step != 3; ++step) flight->advance({});
        renderer->render(flight->world(), flight->camera(), flight->frame_number(), static_cast<uint16_t>(flight->timer()), flight->random_stream(), frame);
        auto const survey{resources::airfield_survey(original, field)};
        require(!survey.empty(), "airfield has no survey document");
        game::tower_briefing briefing{original.briefing, field};
        briefing.render(frame, assets.file("font16.bin"));
        if(!world::multiple_airfields(original)) break;
      }
      ++worlds;
    }
  }
  require(worlds == 20 + world::fork_worlds_catalog.size(), "missing distributed worlds, or the fork's own");
  auto const flatland{world::load_theatre("other_worlds/flatland")};
  auto const iceworld{world::load_theatre("other_worlds/iceworld")};
  require(flatland.environment.atmosphere_height == 1500 && flatland.environment.sea_level_density == 10000, "Flatland atmosphere is wrong");
  require(iceworld.environment.gravity == -16 && iceworld.environment.atmosphere_height == 20000, "Iceworld physics is wrong");
  require(world::multiple_airfields(flatland), "nine-airfield campaign was flattened to RDU");
  unsigned int local_objectives{0};
  for(unsigned int field{0}; field != world::airfield_count; ++field) {
    auto const start{world::airfield_start(flatland, field)};
    require(world::nearest_airfield(flatland, start) == field, "airfield IDs do not match native tower sections");
    local_objectives += resources::survey_airfield(flatland, field).objectives;
  }
  auto single{world::theatre{flatland}};
  for(auto &object : single.objects) {
    if(object.type == world::object_type::control_tower && world::airfield_for(object.position) != world::central_airfield) object.flags = 0;
  }
  require(local_objectives == resources::survey_airfield(single).objectives, "airfield partitions lose or duplicate objectives");

  game::campaign_store campaign{scratch};
  campaign.create_pilot("World Traveller");
  campaign.open_theatre("morning", world::load_theatre("morning"));
  game::sortie_statistics result{
    .objectives_completed{7},
  };
  result.mark(game::sortie_status::home);
  result.mark(game::sortie_status::landed);
  campaign.finish_sortie("morning", world::load_theatre("morning"), result);
  require(campaign.active_pilot()->rank() == game::pilot_rank::captain, "Earth progression changed");
  auto const earth_bytes{std::vector<uint8_t>{campaign.active_pilot()->native_data().begin(), campaign.active_pilot()->native_data().end()}};
  campaign.select_campaign(world::campaign_id::other_worlds);
  require(campaign.active_pilot() && campaign.active_pilot()->name() == "World Traveller", "campaign switch lost pilot identity");
  require(campaign.active_pilot()->sorties() == 0 && campaign.theatres().empty(), "Earth progress leaked into expansion");
  campaign.open_theatre("other_worlds/flatland", flatland);
  result.objectives_completed = 20;
  campaign.finish_sortie("other_worlds/flatland", flatland, result);
  require(campaign.active_pilot()->rank() == game::pilot_rank::major, "expansion Major promotion is missing");
  campaign.select_campaign(world::campaign_id::earth);
  require(std::ranges::equal(campaign.active_pilot()->native_data(), earth_bytes), "expansion mutated Earth career");
  campaign.rename_pilot(0, "Both Campaigns");
  campaign.select_campaign(world::campaign_id::other_worlds);
  require(campaign.active_pilot()->name() == "Both Campaigns" && campaign.load_world("other_worlds/flatland").has_value(), "rename lost expansion ownership");
  game::campaign_store reopened{scratch};
  reopened.select_campaign(world::campaign_id::other_worlds);
  require(reopened.pilots().size() == 1 && reopened.pilots()[0].sorties() == 1, "expansion career did not survive restart");

  auto front{std::make_unique<game::front_end>(assets, reopened, true)};
  front->options().classic_menus = true;
  // main applies command-line settings to the front end's settings for one run; choosing a campaign keeps them out of redux.cfg.
  auto const stored_fov{game::preferences::load(scratch / "redux.cfg").scene.horizontal_fov};
  front->options().scene.horizontal_fov = stored_fov + 7;
  front->character('s');
  require(front->current_page() == game::interface_page::campaigns, "combined campaign selector is unreachable");
  front->character('o');
  require(front->current_page() == game::interface_page::new_theatre, "expansion list is unreachable");
  front->command(end);
  front->command(accept);
  require(reopened.theatres().size() == 2, "last expansion world could not be selected");
  front->character('f');
  front->command(accept);
  auto launch{front->take_launch()};
  if(!launch) {
    front->command(accept);
    launch = front->take_launch();
  }
  // the last of the list, after White Sands: the fork's own world
  require(launch && launch->theatre == world::theatres(world::theatre_group::other_worlds).back().name, "expansion menu launched the wrong world");
  // The menus reopen on the campaign chosen last, so the pilot's expansion theatres are still listed after a restart.
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::other_worlds, "the chosen campaign was not saved");
  // The opening still shows the Earth title, with its own music, though the restored campaign's menus follow.
  {
    game::campaign_store introduced{scratch};
    game::front_end opening{assets, introduced, false};
    opening.options().classic_menus = true;
    for(unsigned int step{0}; step != 1000 && opening.current_page() != game::interface_page::title; ++step) {
      opening.command(accept);
      opening.advance(1.0);
    }
    require(opening.current_page() == game::interface_page::title && opening.music() == corncob::audio::music_cue::title, "the opening's Earth title played another campaign's music");
    opening.command(cancel);
    require(opening.current_page() == game::interface_page::menu && opening.music() == corncob::audio::music_cue::other_menus, "the restored campaign's menus lost their music");
  }
  require(game::preferences::load(scratch / "redux.cfg").scene.horizontal_fov == stored_fov, "choosing a campaign saved this run's command-line settings");
  game::campaign_store restarted{scratch};
  auto relaunched{std::make_unique<game::front_end>(assets, restarted, true)};
  relaunched->options().classic_menus = true;
  require(restarted.current_campaign() == world::campaign_id::other_worlds && restarted.theatres().size() == 2 && restarted.active_theatre() == 1u,
    "a restart lost the pilot's open expansion theatres");
  // The practice worlds are their own group within the expansion's campaign, and reopen on their own list.
  relaunched->character('s');
  relaunched->character('p');
  require(relaunched->current_page() == game::interface_page::new_theatre, "practice list is unreachable");
  relaunched.reset();
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::practice, "the practice group was not saved");
  game::campaign_store practising{scratch};
  auto const practice_front{std::make_unique<game::front_end>(assets, practising, true)};
  practice_front->options().classic_menus = true;
  practice_front->character('c');
  practice_front->character('o');
  require(practice_front->current_page() == game::interface_page::new_theatre, "the theatre list is unreachable after a restart");
  practice_front->command(end);
  practice_front->command(accept);
  require(practising.current_campaign() == world::campaign_id::other_worlds && practising.theatres().size() == 3
    && practising.theatres().back().definition == world::practice_catalog.back().name, "a restart did not reopen on the practice worlds");
  // Playing a demonstration switches to the practice worlds for the flight, without choosing them for the next run.
  practice_front->command(cancel);
  require(practice_front->current_page() == game::interface_page::menu, "the theatre menu did not return to the main menu");
  practice_front->character('s');
  practice_front->character('e');
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::earth, "the Earth campaign was not saved");
  practice_front->command(cancel);
  practice_front->command(cancel);
  require(practice_front->current_page() == game::interface_page::menu, "the Earth theatre list did not return to the main menu");
  practice_front->character('s');
  practice_front->character('d');
  require(practice_front->current_page() == game::interface_page::demonstrations, "the demonstrations are unreachable");
  practice_front->character('1');
  require(practice_front->take_launch().has_value(), "the demonstration did not launch");
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::earth, "watching a demonstration changed the saved campaign");
  // A theatre saved under the builder's old, cut-off title is listed under its title now.
  practising.select_campaign(world::campaign_id::other_worlds);
  auto const &builder_world{world::practice_catalog.front()};
  practising.open_theatre(builder_world.name, world::load_theatre(builder_world.name));
  auto const saved_builder{practising.theatres().back()};
  require(saved_builder.definition == builder_world.name, "the builder's theatre did not open");
  auto const header_path{scratch / "other_worlds" / "THT" / (std::to_string(saved_builder.number) + ".THT")};
  auto header{corncob::platform::read_binary(header_path)};
  std::string_view constexpr old_title{"Mission builder: empty airf"};
  std::ranges::copy(old_title, header.begin());
  header[old_title.size()] = 0;
  corncob::platform::write_binary(header_path, header);
  require(practising.theatres().back().title == builder_world.title, "a theatre saved under the old builder title kept it");
  // Nor does watching the Other Worlds title animation choose that campaign.
  auto const viewer{std::make_unique<game::front_end>(assets, practising, true)};
  viewer->options().classic_menus = true;
  viewer->character('s');
  viewer->character('t');
  require(viewer->current_page() == game::interface_page::title, "the Other Worlds title animation is unreachable");
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::earth, "watching the title animation changed the saved campaign");
  // Opening a theatre from the list the show left on screen chooses that campaign after all.
  viewer->command(cancel);
  require(viewer->current_page() == game::interface_page::menu, "the title animation did not return to the main menu");
  viewer->character('c');
  viewer->character('o');
  require(viewer->current_page() == game::interface_page::new_theatre, "the theatre list is unreachable after the show");
  viewer->command(accept);
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::other_worlds, "opening a theatre after the show did not choose its campaign");
  // The open theatres mix Other Worlds and practice; activating one remembers its own group, not the list on screen.
  auto const activate{[&](world::theatre_group const shown, world::theatre_group const wanted) {
    viewer->command(cancel);
    viewer->command(cancel);
    require(viewer->current_page() == game::interface_page::menu, "the theatre menus did not return to the main menu");
    viewer->character('s');
    viewer->character(shown == world::theatre_group::practice ? 'p' : 'o');
    viewer->command(cancel);
    viewer->character('a');
    require(viewer->current_page() == game::interface_page::open_theatre, "the open theatres are unreachable");
    auto const open{practising.theatres()};
    auto const chosen{std::ranges::find_if(open, [&](auto const &theatre){return world::group_for(theatre.definition) == wanted;})};
    require(chosen != open.end(), "the mixed list lacks a theatre to activate");
    for(auto step{open.begin()}; step != chosen; ++step) viewer->command(down);
    viewer->command(accept);
    require(game::preferences::load(scratch / "redux.cfg").world_group == wanted, "activating an open theatre saved the group on screen instead of its own");
  }};
  activate(world::theatre_group::practice, world::theatre_group::other_worlds);
  activate(world::theatre_group::other_worlds, world::theatre_group::practice);
  // The builder's shortcut opens a theatre as well, so it chooses the campaign the show left on screen.
  viewer->command(cancel);
  viewer->character('s');
  viewer->character('e');
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::earth, "the Earth campaign was not saved again");
  viewer->command(cancel);
  viewer->command(cancel);
  viewer->character('s');
  viewer->character('t');
  viewer->command(cancel);
  viewer->character('c');
  viewer->character('o');
  require(viewer->current_page() == game::interface_page::new_theatre, "the theatre list is unreachable after the second show");
  viewer->character('b');
  auto const building{viewer->take_launch()};
  require(building && building->editing, "the builder shortcut did not launch");
  require(game::preferences::load(scratch / "redux.cfg").world_group == world::theatre_group::other_worlds, "building in a theatre after the show did not choose its campaign");
  // An explicit flight model holds over the restored campaign's pilot setting, as main applies it.
  game::campaign_store resumed{scratch};
  bool const restored_beginner{[&]{
    resumed.select_campaign(world::campaign_id::other_worlds);
    bool const beginner{!resumed.active_pilot() || resumed.active_pilot()->beginner_flight()};
    resumed.select_campaign(world::campaign_id::earth);
    return beginner;
  }()};
  auto const flown{std::make_unique<game::front_end>(assets, resumed, true, false, game::control_setup{.joystick_device{-2}, .beginner_flight{!restored_beginner}})};
  flown->options().classic_menus = true;
  require(resumed.current_campaign() == world::campaign_id::other_worlds && flown->flight_controls().beginner_flight == restored_beginner,
    "the restored campaign did not bring its pilot's flight model");
  flown->override_flight_model(!restored_beginner);
  require(flown->flight_controls().beginner_flight == !restored_beginner, "an explicit flight model was not kept");
  // The builder changes only the opened copy, and its cursor never leaks into a native saved universe.
  game::mission_builder builder{single, geometry};
  unsigned int const count_before{static_cast<unsigned int>(std::ranges::count_if(single.objects, [](auto const &object){return object.has(world::object_flag::present);} ))};
  builder.command(game::builder_command::cursor);
  builder.command(game::builder_command::create);
  auto const selected{builder.selected_object()};
  require(selected.has_value(), "builder did not select its newly created object");
  builder.command(game::builder_command::next_quality);
  builder.command(game::builder_command::special);
  builder.command(game::builder_command::complete);
  require(single.objects[*selected].quality() == 1 && single.objects[*selected].has(world::object_flag::special)
    && single.objects[*selected].has(world::object_flag::objective_complete), "builder did not apply native quality/special/completion fields");
  builder.command(game::builder_command::next_type);
  require(single.objects[*selected].type != world::object_type::generator_orb, "builder did not cycle object definitions");
  auto const edited{world::decode_theatre(world::encode_theatre(single))};
  require(edited.objects.size() == count_before + 1, "editor cursor leaked into an exported world");
  builder.command(game::builder_command::erase);
  require(world::decode_theatre(world::encode_theatre(single)).objects.size() == count_before, "builder deletion did not persist");
  auto editor_session{std::make_unique<game::session>(geometry, world::load_theatre("other_worlds/default"))};
  editor_session->begin_builder();
  unsigned int rendered{0};
  auto draw_editor{[&]{++rendered;}};
  editor_session->advance({}, std::function_ref<void()>{draw_editor});
  require(rendered == 1, "builder failed to refresh the native flight frame");
  corncob::graphics::title_sequence expansion_title{expansion, true};
  corncob::render::framebuffer title_frame;
  for(unsigned int tick{0}; tick != 450; ++tick) expansion_title.advance(.05);
  expansion_title.render(title_frame);
  require(title_frame.width == 320 && title_frame.height == 200, "expansion title has invalid dimensions");
  // A full required-world completion grants General and shows the expansion's original celebration.
  game::campaign_store victory{scratch / "victory"};
  victory.create_pilot("Campaign Master");
  victory.select_campaign(world::campaign_id::other_worlds);
  game::pilot_record prior;
  for(auto const &definition : world::other_worlds_catalog) {
    if(!definition.required) continue;
    auto completed{world::load_theatre(definition.name)};
    for(auto &object : completed.objects) object.flags |= std::to_underlying(world::object_flag::objective_complete);
    victory.open_theatre(definition.name, completed);
    prior = *victory.active_pilot();
    victory.finish_sortie(definition.name, completed, result);
  }
  require(victory.active_pilot()->rank() == game::pilot_rank::general, "required expansion campaign did not grant General");
  auto celebration{std::make_unique<game::front_end>(assets, victory, true)};
  celebration->options().classic_menus = true;
  celebration->finish_sortie(result, &prior);
  for(unsigned int page{0}; page != 40 && celebration->current_page() != game::interface_page::campaign_victory; ++page) celebration->command(accept);
  require(celebration->current_page() == game::interface_page::campaign_victory, "Master of Corncob celebration was omitted");
  celebration->render(title_frame);
  celebration->command(accept);
  require(celebration->current_page() == game::interface_page::menu, "campaign completion did not return to the unified menu");
  // Deleting the shared identity must retire both careers and their separately owned universes.
  reopened.delete_pilot(0);
  reopened.select_campaign(world::campaign_id::earth);
  require(reopened.pilots().empty() && reopened.theatres().empty(), "pilot deletion orphaned an Earth career");
  reopened.select_campaign(world::campaign_id::other_worlds);
  require(reopened.pilots().empty() && reopened.theatres().empty(), "pilot deletion orphaned an expansion career");
  std::cout << worlds << " worlds rendered; native-format campaign isolation, airfields, physics and menu launches pass\n";
}
