#include "front_end.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <format>
#include <sstream>
#include <utility>
#include <vector>
#include "platform/storage.h"
#include "game/report_format.h"
#include "game/two_players.h"
#include "render/palette.h"
#include "resources/airfield_survey.h"
#include "resources/assets.h"
#include "resources/documentation.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"
#include "world/world.h"

namespace corncob::game {

namespace {

int constexpr whole_text{1'000'000};                                           // Lines, more than any text has.

render::rgba_pixel constexpr white{255, 255, 255}, grey{170, 170, 170}, yellow{255, 255, 85}, blue{0, 0, 170};

} // anonymous namespace

front_end::front_end(resources::collection const &assets, campaign_store &campaign, bool const skip_intro, bool const start_in_flight, std::optional<control_setup> const controls, std::optional<bool> const music_enabled) :
  assets{assets},
  expansion_assets{resources::other_worlds_asset(), &assets},
  campaign{campaign},
  menu_font{assets.menu_font()},
  training{campaign.training_settings()},
  controls{controls.value_or(control_setup{
    .joystick_device{campaign.keyboard_control() ? -2 : -1},
    .beginner_flight{!campaign.active_pilot() || campaign.active_pilot()->beginner_flight()},
  })},
  stories{assets.story()},
  outcomes{campaign_assets().outcomes()},
  music_on{music_enabled.value_or(campaign.music_enabled())} {
  /// One state machine replaces the original title, menu, help and outcome helper processes
  settings = preferences::load(campaign.root_directory() / "redux.cfg");
  page = start_in_flight ? interface_page::flight : skip_intro ? interface_page::menu : interface_page::story;
  selection = first_choice(page);
  group = campaign.current_campaign() == world::campaign_id::earth ? world::theatre_group::earth : world::theatre_group::other_worlds;
  // The menus reopen on the campaign chosen last, which lists the pilot's open theatres in it.
  // One whose saved worlds can't be read is told of, and the menus open on the other.
  if(!start_in_flight && settings.world_group != world::theatre_group::earth && settings.world_group != group) attempt([this]{choose_group(settings.world_group);});
  session_running = start_in_flight;
  saved_theatres = campaign.theatres();
  combat_invulnerable = campaign.combat_invincible();
  comments_enabled = campaign.inflight_comments();
  for(auto const name : {"img/3d2.img", "img/3d3.img", "img/3d4.img", "img/3d5.img", "img/3d6.img",
    "img/3d7.img", "img/3d8.img", "img/3d9.img", "img/3d10.img", "img/3d13.img"}) help_screens.push_back(resources::decode_cockpit_mask(assets.file(name)));
}
unsigned int front_end::first_choice(interface_page const of) const noexcept {
  /// The original main menu opens on its training missions
  return of == interface_page::menu && settings.classic_menus && !session_running ? 2 : 0;
}
resources::collection const &front_end::campaign_assets() const noexcept {
  return campaign.current_campaign() == world::campaign_id::earth ? assets : expansion_assets;
}
void front_end::choose_group(world::theatre_group const selected, bool const remember) {
  /// A saved world of the campaign's that can't be read leaves the menus in the campaign they were in, whose worlds they show
  auto const former{campaign.current_campaign()};
  campaign.select_campaign(selected == world::theatre_group::earth ? world::campaign_id::earth : world::campaign_id::other_worlds);
  try {
    saved_theatres = campaign.theatres();
  } catch(std::exception const &) {
    campaign.select_campaign(former);
    throw;
  }
  group = selected;
  sync_pilot();
  outcomes = campaign_assets().outcomes();
  remembered_selection[interface_page::new_theatre] = 0;
  list_top.reset();
  if(remember) remember_group(group);
}
void front_end::remember_group(world::theatre_group const chosen) {
  /// The next run's menus open on the group chosen
  if(settings.world_group != chosen) remember([chosen](preferences &kept){kept.world_group = chosen;});
}
void front_end::remember(std::function<void(preferences &)> const &change) {
  change(settings);
  try {
    // Only this key changes on disk, so settings given on the command line for this run are not kept with it.
    auto const path{campaign.root_directory() / "redux.cfg"};
    auto stored{preferences::load(path)};
    change(stored);
    stored.save(path);
  } catch(std::exception const &) {
    // Only where the next run's menus start depends on it; leaving Options reports a settings file that cannot be written.
  }
}
void front_end::navigate(interface_page const destination) {
  /// Each original menu remembers its highlighted entry when a child screen closes
  if(destination == interface_page::missions && page != interface_page::mission) {
    try {
      list_missions();                                                         // Which may have changed since it showed.
    } catch(std::exception const &error) {
      // A saved world can't be read, nor could it on any way back here: a notice just read may have told of it already.
      if(page == interface_page::notice) {
        navigate(interface_page::menu);
      } else {
        notice(error.what());
        notice_before = interface_page::menu;
      }
      return;
    }
  }
  remembered_selection[page] = selection;
  list_top.reset();
  page = destination;
  auto const found{remembered_selection.find(page)};
  selection = found == remembered_selection.end() ? first_choice(page) : found->second;
  if(page == interface_page::menu || page == interface_page::more || page == interface_page::missions) menu_before = page;
  if(page == interface_page::bindings && !shows_keys()) scroll = selection = 0;
  if(!fills_screen(page)) return;
  // Not one that has gone since, nor one that only the original's page shows.
  selection = std::min(selection, choice_count() - 1);
  if(auto const choices{page_choices()}; !choices.empty() && !std::ranges::contains(choices, selection, &page_choice::index)) selection = choices.front().index;
  if(page == interface_page::pilot_name) wants_typing = true;
  fit_text();
}
void front_end::sync_pilot() {
  /// Activating a different career restores that pilot's menu preferences
  training = campaign.training_settings();
  controls.beginner_flight = !campaign.active_pilot() || campaign.active_pilot()->beginner_flight();
  saved_theatres = campaign.theatres();
  combat_invulnerable = campaign.combat_invincible();
  comments_enabled = campaign.inflight_comments();
}
std::string_view front_end::document_text(std::string_view const name) const {
  return resources::documentation_text(campaign.current_campaign() == world::campaign_id::other_worlds, name);
}
void front_end::document(std::string_view text, unsigned int const section) {
  /// Form feeds separate the original documentation chapters and context-sensitive menu help
  for(unsigned int n{0}; n < section; ++n) {
    auto const split{text.find('\f')};
    if(split == std::string_view::npos) throw std::invalid_argument{"missing original documentation section"};
    text.remove_prefix(split + 1);
  }
  text = text.substr(0, text.find('\f'));
  std::istringstream input{std::string{text}};
  std::string line;
  document_lines.clear();
  while(std::getline(input, line)) {
    if(!line.empty() && line.back() == '\r') line.pop_back();
    document_lines.push_back(line);
  }
  scroll = 0;
  write_text();
}
void front_end::information(unsigned int const section) {
  /// Menu information is separate from F4's original in-flight artwork
  static std::array<std::string_view, 9> constexpr names{"", "Main menu", "Pilots", "Worlds", "", "", "Training", "Scores", "Deleting scores"};
  document_name = names.at(section);
  information_return = page;
  information_section = section;
  document(document_text("moag.inf"), section);
  if(!document_lines.empty()) document_lines.erase(document_lines.begin());
  navigate(interface_page::menu_information);
}
void front_end::read_manual() {
  document_chapter = 0;
  numeric_input.clear();
  document(document_text("corncob.doc"), 0);
  navigate(interface_page::documentation);
  selection = 0;
}
void front_end::read_text(std::string_view const name) {
  auto text{std::string{document_text(name)}};
  std::ranges::replace(text, '\f', '\n');
  document(text, 0);
  document_name = name == "hints.txt" ? "Hints" : "Builder's manual";
  information_return = page;
  navigate(interface_page::registration);
}
void front_end::read_registration() {
  document(document_text("moag.inf"), 9);
  document_name = "Registration";
  if(!document_lines.empty()) document_lines.erase(document_lines.begin());
  information_return = page;
  navigate(interface_page::registration);
}
void front_end::save_manuals() {
  auto const directory{std::filesystem::absolute(campaign.save_directory() / "documentation").lexically_normal()};
  for(auto const name : {"earth", "other_worlds", "hints", "mission_builder"}) platform::write_binary(directory / (std::string{name} + ".pdf"), resources::documentation_pdf(name));
  notice("PDF manuals saved to:\n" + directory.string() + "\n\nearth.pdf, other_worlds.pdf, hints.pdf, mission_builder.pdf");
}
void front_end::build_world() {
  choose_group(world::theatre_group::practice);
  navigate(interface_page::new_theatre);
  selection = 0;
  character('b');
}
void front_end::play_title() {
  choose_group(world::theatre_group::other_worlds, false);                     // Watching its title animation is not choosing a campaign.
  title.emplace(expansion_assets, true);
  if(!settings.classic_menus) {                                                // The original menus go back to the main one.
    remembered_selection[page] = selection;
    title_before = page;
  }
  page = interface_page::title;
}
void front_end::toggle_music() {
  music_on = !music_on;
  campaign.music_enabled(music_on);
}
void front_end::notice(std::string message) {
  /// Report a failed operation inside the same menu without discarding its selection or saved state. One raised over another
  /// leads back to where that did
  if(page == interface_page::bindings && return_page == interface_page::notice) return_page = notice_before;
  if(page != interface_page::notice) notice_before = page;
  feedback = std::move(message);
  ++notices;
  navigate(interface_page::notice);
}
void front_end::attempt(std::function<void()> const &act) {
  try {
    act();
  } catch(std::exception const &error) {
    notice(error.what());
  }
}
void front_end::launch_combat() {
  /// A combat flight resumes the active saved theater; selecting a different definition alone does not reset it
  auto const &worlds{saved_theatres};
  auto const active{campaign.active_theatre()};
  if(!active || *active >= worlds.size()) {
    notice("Sorry, there is no active theater-of-operation.\nOpen or activate a theater before choosing Fly mission.");
    return;
  }
  prepared_world = campaign.load_world(worlds[*active].definition);
  starting_airfield = prepared_world ? world::nearest_airfield(*prepared_world, prepared_world->start) : world::central_airfield;
  prepared_launch = launch_request{
    .theatre{worlds[*active].definition},
    .invincible{combat_invulnerable},
    .comments{comments_enabled},
    .airfield{starting_airfield},
  };
  navigate(prepared_world && resources::survey_airfield(*prepared_world, world::airfield_count).objectives == 0
    ? interface_page::no_objectives : interface_page::starting_airfield);
  if(page == interface_page::starting_airfield) choose_airfield();
}
void front_end::choose_airfield() {
  /// The one to start from, which is the one row of a world with no other
  if(page != interface_page::starting_airfield) navigate(interface_page::starting_airfield);
  selection = fills_screen(page) ? std::min(starting_airfield, choice_count() - 1) : starting_airfield;
}
void front_end::open_chosen_world() {
  /// The worlds already open are read first, so that nothing is opened beside one that can't be
  saved_theatres = campaign.theatres();
  auto const &definition{world::theatres(group)[selection]};
  campaign.open_theatre(definition.name, world::load_theatre(definition.name));
  saved_theatres = campaign.theatres();
  remember_group(group);                                                       // Opening a theatre chooses its campaign, even after a show.
}
void front_end::launch() {
  /// The one way out of the menus to a mission, which is remembered to fly again. The saved worlds are read as it ends, so one
  /// that can't be is told of here
  saved_theatres = campaign.theatres();
  pending_launch = std::exchange(prepared_launch, std::nullopt);
  offers_again = true;
  auto const *const pilot{campaign.active_pilot()};
  flown_mission flown{.theatre{pending_launch->theatre}, .pilot{pilot ? pilot->name() : ""}};
  if(flown.training()) {
    flown.trained_in = group;
  } else {
    flown.airfield = pending_launch->airfield;
  }
  if(settings.last_mission != flown) remember([&flown](preferences &kept){kept.last_mission = flown;});
}
void front_end::launch_two_players() {
  /// Not one of the pilot's missions, so it isn't what flies again
  if(*two_player_pad) {
    pending_launch = launch_request{
      .theatre{two_player_world},
      .comments{false},
      .two_players{true},
    };
  } else {
    notice("Two players need a controller: one for the second player,\nwith the first at the keyboard, or one each.\nConnect one and choose this again.");
  }
}
launch_request front_end::training_launch() const {
  return {
    .theatre{"training"},
    .training{training},
    .invincible{training.invincible},
    .comments{comments_enabled},
  };
}
bool front_end::ready_to_fly() {
  if(campaign.can_fly()) return true;
  notice("This pilot is not available for duty.");
  return false;
}
void front_end::finish_reports() {
  again_once_alive = false;
  if(std::exchange(pending_campaign_victory, false)) {
    navigate(interface_page::campaign_victory);
    return;
  }
  /// MOAG returns an unavailable named pilot to the roster and resumes with the disposable trainee
  if(!campaign.can_fly()) campaign.deactivate();
  return_home();                                                               // First, so that a saved world that can't be read is told of there.
  sync_pilot();
}
void front_end::return_home() {
  navigate(interface_page::menu);
  if(at_home()) selection = 0;                                                 // To fly again.
}
void front_end::accept() {
  /// Reproduce MOAG's menu hierarchy while retaining one native session and save store
  try {
    switch(page) {
    case interface_page::radio:
      radio.reset();
      page = interface_page::flight;
      pending_map = std::exchange(map_after_radio, false);
      break;
    case interface_page::ending:
      ending->toggle_warp();
      break;
    case interface_page::title:
      title.reset();
      navigate(std::exchange(title_before, interface_page::menu));
      break;
    case interface_page::story:
      advancing_story = true;
      break;
    case interface_page::menu:
      if(session_running) {
        if(selection == 0) {
          page = interface_page::flight;
        } else if(selection == 1) {
          navigate(interface_page::control_setup);
        } else if(selection == 2) {
          show_flight_help();
        } else {
          ask_to_end_sortie();
        }
      } else if(at_home()) {
        switch(selection) {
        case 0:
          fly_again();
          break;
        case 1:
          open_missions();
          break;
        case 2:
          navigate(interface_page::roster);
          break;
        case 3:
          navigate(interface_page::control_setup);
          break;
        default:
          navigate(interface_page::more);
          break;
        }
      } else {
        switch(selection) {
        case 0:
          navigate(interface_page::roster);
          break;
        case 1:
          navigate(interface_page::theatres);
          break;
        case 2:
          navigate(interface_page::training);
          break;
        case 3:
          navigate(interface_page::high_score_menu);
          break;
        case 4:
          navigate(interface_page::campaigns);
          break;
        case 5:
          navigate(interface_page::control_setup);
          break;
        case 6:
          toggle_music();
          break;
        case 7:
          read_manual();
          break;
        case 8:
          save_manuals();
          break;
        case 9:
          information(1);
          break;
        case 10:
          leave_game();
          break;
        case 11:
          launch_two_players();
          break;
        }
      }
      break;
    case interface_page::more:
      choose_more();
      break;
    case interface_page::leaving:
      if(selection == 0) {
        quit_requested = true;
      } else {
        navigate(menu_before);
      }
      break;
    case interface_page::campaigns:
      if(selection < 3) {
        choose_group(static_cast<world::theatre_group>(selection));
        navigate(interface_page::new_theatre);
      } else if(selection == 3) {
        demonstrations_before = page;
        navigate(interface_page::demonstrations);
      } else if(selection == 4) {
        build_world();
      } else if(selection < 7) {
        read_text(selection == 5 ? "mbuilder.doc" : "hints.txt");
      } else if(selection == 7) {
        play_title();
      } else {
        navigate(menu_before);
      }
      break;
    case interface_page::demonstrations:
      if(selection == 3) {
        navigate(demonstrations_before);
      } else {
        choose_group(world::theatre_group::practice, false);                // Playing a demonstration is not choosing a campaign.
        std::array<std::string_view, 3> constexpr recordings{"demo1", "demo5", "demo6"};
        pending_launch = launch_request{
          .theatre{"other_worlds/demo1"},
          .comments{false},
          .recording{recordings[selection]},
        };
      }
      break;
    case interface_page::roster:
      if(selection == 0) {
        renaming = false;
        entered_name.clear();
        navigate(interface_page::pilot_name);
      } else if(selection == 2) {
        campaign.deactivate();
        stand_down();
        sync_pilot();
      } else if(selection == 7) {
        information(2);
      } else if(selection == 8) {
        navigate(interface_page::menu);
      } else if(campaign.pilots().empty()) {
        notice("There are no pilots in the list.\nYou will have to create one first.");
      } else {
        pilot_action = selection == 1 ? roster_action::activate : selection == 3 ? roster_action::remove
          : selection == 4 ? roster_action::resurrect : selection == 5 ? roster_action::rename : roster_action::records;
        pilot_index = 0;
        if(pilot_action == roster_action::records) {
          detailed_records = false;
          navigate(interface_page::records);
        } else {
          navigate(interface_page::pilots);
          selection = 0;
        }
      }
      break;
    case interface_page::pilots:
      pilot_index = selection;
      switch(pilot_action) {
      case roster_action::activate:
        if(campaign.pilots()[pilot_index].unavailable() || campaign.pilots()[pilot_index].suspended_until() > report_time()) {
          navigate(interface_page::unavailable_pilot);
        } else {
          campaign.activate(pilot_index);
          navigate(interface_page::roster);
          sync_pilot();
        }
        break;
      case roster_action::remove:
        navigate(interface_page::pilot_delete);
        break;
      case roster_action::rename:
        renaming = true;
        entered_name = campaign.pilots()[pilot_index].name();
        navigate(interface_page::pilot_name);
        break;
      case roster_action::resurrect:
        if(!campaign.pilots()[pilot_index].unavailable()) {
          navigate(interface_page::unavailable_pilot);
        } else {
          navigate(interface_page::pilot_resurrect);
        }
        break;
      case roster_action::records:
        detailed_records = false;
        navigate(interface_page::records);
        break;
      }
      break;
    case interface_page::pilot_delete: {
      auto const gone{campaign.pilots()[pilot_index]};
      campaign.delete_pilot(pilot_index);
      // Deleting the active pilot leaves duty to the trainee, as deactivating them does; a later pilot of the name is another.
      if(gone.selected() || (settings.last_mission && settings.last_mission->pilot == gone.name())) stand_down();
      navigate(interface_page::roster);                                        // First, so that a saved world that can't be read is told of there.
      sync_pilot();
      break;
    }
    case interface_page::pilot_resurrect:
      campaign.resurrect(pilot_index);
      navigate(campaign.pilots()[pilot_index].selected() ? interface_page::roster : interface_page::resurrect_activate);
      break;
    case interface_page::unavailable_pilot:
      if(again_once_alive) {
        leave_pilot();
      } else {
        navigate(interface_page::roster);
      }
      break;
    case interface_page::resurrect_activate:
      leave_inactive();
      break;
    case interface_page::pilot_name:
      if(renaming) {
        std::string const former{campaign.pilots()[pilot_index].name()};
        campaign.rename_pilot(pilot_index, entered_name);
        if(settings.last_mission && settings.last_mission->pilot == former) {
          remember([&](preferences &kept){if(kept.last_mission) kept.last_mission->pilot = campaign.pilots()[pilot_index].name();});
        }
        navigate(interface_page::roster);
      } else {
        pilot_record const validated{entered_name};
        if(std::ranges::any_of(campaign.pilots(), [&](auto const &pilot){
          return pilot.name() == validated.name();
        })) {
          throw std::invalid_argument{"Sorry, that pilot already exists."};
        }
        navigate(interface_page::pilot_activate);
        selection = 0;
      }
      break;
    case interface_page::pilot_activate:
      campaign.create_pilot(entered_name, selection == 0);
      navigate(interface_page::roster);
      sync_pilot();
      break;
    case interface_page::records:
    case interface_page::medals:
      navigate(interface_page::roster);
      break;
    case interface_page::boss:
      leave_boss();
      break;
    case interface_page::current_score:
      page = interface_page::flight;
      break;
    case interface_page::sortie_summary:
      announcement_index = 0;
      if(announcements.empty()) {
        navigate(interface_page::post_mission_report);
      } else {
        navigate(interface_page::career_announcement);
      }
      break;
    case interface_page::campaign_victory:
    case interface_page::post_mission_report:
      finish_reports();
      break;
    case interface_page::career_announcement:
      if(++announcement_index == announcements.size()) navigate(interface_page::post_mission_report);
      break;
    case interface_page::control_setup:
      if(chosen_option() == 0) {
        return_page = interface_page::control_setup;
        choose_touch_tab();
        navigate(interface_page::bindings);
      } else if(chosen_option() == 33) {
        save_settings();
        navigate(interface_page::menu);
      } else {
        adjust_setting(1);
      }
      break;
    case interface_page::bindings:
      if(!shows_keys()) {
        navigate(return_page);
      } else if(selection < settings.bindings.size()) {
        binding_capture = true;
      } else if(selection == settings.bindings.size()) {
        settings.bindings = default_bindings();
        save_settings();
      } else {
        navigate(return_page);
      }
      break;
    case interface_page::training:
      switch(selection) {
      case 0:
        if(!ready_to_fly()) break;
        prepared_launch = training_launch();
        navigate(interface_page::mission_briefing);
        break;
      case 1:
        navigate(interface_page::training_wickedness);
        break;
      case 2:
        navigate(interface_page::training_counts);
        break;
      case 3:
        training = {};
        campaign.training_settings(training);
        break;
      case 4:
        training.invincible = !training.invincible;
        campaign.training_settings(training);
        break;
      case 5:
        information(6);
        break;
      case 6:
        navigate(menu_before);
        break;
      }
      break;
    case interface_page::missions:
      focus(interface_page::mission);
      break;
    case interface_page::mission:
      press_mission_button(std::string_view{training_tab ? "fm" : "fam"}.at(selection));
      break;
    case interface_page::training_wickedness:
    case interface_page::training_counts:
      if(selection == 3) {
        navigate(interface_page::training);
      } else if(shows_steps()) {
        step_training(1);
      } else {
        training_editor = page;
        training_field = selection;
        numeric_input.clear();
        navigate(interface_page::training_value);
      }
      break;
    case interface_page::training_value:
      if(!numeric_input.empty()) {
        unsigned int const value{static_cast<unsigned int>(std::stoi(numeric_input))};
        bool const quality{training_editor == interface_page::training_wickedness};
        if(value > (quality ? 8u : world::training_defence::maximum_menu_count)) {
          feedback = quality ? "Enter a value from 0 to 8" : "Enter a value from 0 to 25";
          break;
        }
        auto &defence{training_field == 0 ? training.kla : training_field == 1 ? training.vehicles : training.aaa};
        if(quality) {
          defence.quality = static_cast<int>(value) - 1;
        } else {
          defence.count = value;
        }
        campaign.training_settings(training);
      }
      feedback.clear();
      navigate(training_editor);
      break;
    case interface_page::theatres:
      switch(selection) {
      case 0:
        if(!ready_to_fly()) break;
        launch_before = interface_page::theatres;
        straight = false;
        launch_combat();
        break;
      case 1:
        navigate(interface_page::new_theatre);
        break;
      case 2:
      case 3:
      case 4:
        if(saved_theatres.empty()) {
          notice("Sorry, this pilot has no open theaters to choose from.");
        } else {
          detailed_records = false;
          navigate(selection == 2 ? interface_page::open_theatre : selection == 3 ? interface_page::theatre_delete : interface_page::theatre_records);
          selection = 0;
        }
        break;
      case 5:
        combat_invulnerable = !combat_invulnerable;
        campaign.combat_invincible(combat_invulnerable);
        break;
      case 6:
        controls.beginner_flight = !controls.beginner_flight;
        campaign.beginner_flight(controls.beginner_flight);
        break;
      case 7:
        comments_enabled = !comments_enabled;
        campaign.inflight_comments(comments_enabled);
        break;
      case 8:
        information(3);
        break;
      case 9:
        navigate(menu_before);
        break;
      }
      break;
    case interface_page::new_theatre:
      open_chosen_world();
      navigate(interface_page::theatres);
      break;
    case interface_page::open_theatre:
      {
      campaign.activate_theatre(selection);
      // One campaign's open theatres mix its groups; a definition no catalogue lists keeps the group on screen.
      auto activated{group};
      try {
        activated = world::group_for(saved_theatres[selection].definition);
      } catch(std::invalid_argument const &) {
      }
      remember_group(activated);
      navigate(interface_page::theatres);
    }
      break;
    case interface_page::theatre_delete:
      asked_world = selection;
      if(!deletes_unasked()) {
        navigate(interface_page::completed_theatre);
        break;
      }
      [[fallthrough]];
    case interface_page::completed_theatre:
      campaign.delete_theatre(asked_world);
      saved_theatres = campaign.theatres();
      navigate(interface_page::theatres);
      break;
    case interface_page::no_objectives:
      if(straight) {
        fly_straight();
      } else {
        choose_airfield();                                                     // As without the question.
      }
      break;
    case interface_page::theatre_records:
      if(detailed_records) {
        detailed_records = false;
        if(!fills_screen(page)) navigate(interface_page::theatres);
      } else {
        detailed_records = true;
      }
      break;
    case interface_page::starting_airfield:
      if(prepared_world && world::multiple_airfields(*prepared_world)) {
        starting_airfield = selection;
        prepared_launch->airfield = starting_airfield;
        world::select_airfield(*prepared_world, starting_airfield);
      }
      if(prepared_world && resources::survey_airfield(*prepared_world, starting_airfield).planes == 0) {
        navigate(interface_page::no_aircraft);
        break;
      }
      [[fallthrough]];
    case interface_page::no_aircraft:
    case interface_page::mission_briefing:
      launch();
      break;
    case interface_page::airfield_information:
      navigate(interface_page::starting_airfield);
      break;
    case interface_page::briefing:
      if(!scrolls_text()) pending_relocation = tower.selected_start();
      else if(selection < mission_starts.size()) pending_relocation = mission_starts[selection].to;
      page = interface_page::flight;
      break;
    case interface_page::high_score_menu:
      if(selection < 3) {
        score_list = selection;
        navigate(interface_page::high_scores);
      } else if(selection == 3) {
        navigate(interface_page::score_delete);
      } else if(selection == 4) {
        information(7);
      } else {
        navigate(menu_before);
      }
      break;
    case interface_page::score_delete:
      if(selection < 3) {
        score_list = selection;
        navigate(interface_page::score_delete_confirmation);
      } else if(selection == 3) {
        information(8);
      } else {
        navigate(interface_page::high_score_menu);
      }
      break;
    case interface_page::score_delete_confirmation:
      campaign.clear_scores(score_list);
      navigate(interface_page::score_delete);
      break;
    case interface_page::high_scores:
      navigate(interface_page::high_score_menu);
      break;
    case interface_page::menu_information:
      navigate(information_return);
      break;
    case interface_page::documentation:
      if(fills_screen(page)) {
        // The chapter chosen in the list, the next, or after the last the list.
        numeric_input.clear();
        document_chapter = document_chapter == 0 ? selection + 1 : (document_chapter + 1) % (static_cast<unsigned int>(chapters().size()) + 1);
        selection = document_chapter == 0 ? 0 : document_chapter - 1;
        list_top.reset();
      } else if(document_chapter == 0 && !numeric_input.empty()) {
        unsigned int const chapter{static_cast<unsigned int>(std::stoi(numeric_input))};
        if(chapter < 1 || chapter > (campaign.current_campaign() == world::campaign_id::earth ? 17u : 22u)) break;
        document_chapter = chapter;
      } else if(++document_chapter > (campaign.current_campaign() == world::campaign_id::earth ? 17u : 22u)) document_chapter = 0;
      numeric_input.clear();
      document(document_text("corncob.doc"), document_chapter);
      break;
    case interface_page::registration:
      navigate(information_return);
      break;
    case interface_page::notice:
      feedback.clear();
      navigate(notice_before);
      break;
    case interface_page::help:
      if(++help_index == help_screens.size()) navigate(return_page);
      break;
    case interface_page::quit_confirmation:
      if(selection == 0) {
        pending_finish = true;
      } else {
        page = interface_page::flight;
      }
      break;
    case interface_page::outcome:
      session_running = false;
      if(latest_result) {
        navigate(interface_page::sortie_summary);
      } else {
        return_home();
      }
      break;
    case interface_page::flight:
      break;
    }
  } catch(std::exception const &error) {
    notice(error.what());
  }
}
void front_end::command(interface_command const command) {
  /// Text readers scroll; entry lists navigate; confirmation dialogs accept only their documented keys
  if(pending_launch) return;                                                   // The page is left already, though the flight is still to come.
  ++acted;
  if(page == interface_page::briefing) {
    if(tower.lines().empty()) {
      page = interface_page::flight;
      return;
    }
    switch(command) {
    case interface_command::up:
      move_briefing(-1);
      break;
    case interface_command::down:
      move_briefing(1);
      break;
    case interface_command::previous:
      move_briefing(-1);
      break;
    case interface_command::next:
      move_briefing(1);
      break;
    case interface_command::page_up:
      move_briefing(-(scrolls_text() ? lay_out_text().rows - 1 : tower_briefing::full_page));
      break;
    case interface_command::page_down:
      move_briefing(scrolls_text() ? lay_out_text().rows - 1 : tower_briefing::full_page);
      break;
    case interface_command::home:
      move_briefing(-whole_text);
      break;
    case interface_command::end:
      move_briefing(whole_text);
      break;
    case interface_command::accept:
      accept();
      break;
    case interface_command::cancel:
    case interface_command::backspace:
      page = interface_page::flight;
      break;
    default:
      break;
    }
    return;
  }
  if(page == interface_page::completed_theatre) {
    navigate(interface_page::theatres);
    return;
  }
  bool const confirmation{page == interface_page::pilot_delete || page == interface_page::pilot_resurrect || page == interface_page::score_delete_confirmation};
  if(confirmation && command != interface_command::accept) {
    navigate(page == interface_page::score_delete_confirmation ? interface_page::score_delete : interface_page::roster);
    return;
  }
  bool const reading{reads_document()};
  unsigned int const visible_lines{page == interface_page::airfield_information || page == interface_page::menu_information ? 15u : 22u};
  auto scroll_to{[&](unsigned int const line){
    unsigned int const count{static_cast<unsigned int>(document_lines.size())};
    scroll = std::min(line, count > visible_lines ? count - visible_lines : 0u);
  }};
  switch(command) {
  case interface_command::any_key:
    if(page == interface_page::pilot_name) wants_typing = true;                // A tap on the name, whose keys may have been put away.
    break;
  case interface_command::accept:
    accept();
    break;
  case interface_command::backspace:
    if(editing_name()) {
      auto &text{page == interface_page::training_value ? numeric_input : entered_name};
      if(!text.empty()) text.pop_back();
    } else if(page == interface_page::documentation && document_chapter == 0 && !numeric_input.empty() && !fills_screen(page)) {
      numeric_input.pop_back();
    } else {
      this->command(interface_command::cancel);
    }
    break;
  case interface_command::up:
  case interface_command::down:
    if(scrolls_text()) {
      scroll_text(command == interface_command::up ? -1 : 1);
    } else if(reading) {
      scroll_to(command == interface_command::up ? (scroll == 0 ? 0 : scroll - 1) : scroll + 1);
    } else if(page == interface_page::records || page == interface_page::medals) {
      unsigned int const count{static_cast<unsigned int>(campaign.pilots().size())};
      pilot_index = (pilot_index + (command == interface_command::up ? count - 1 : 1)) % count;
    } else if(grouped_options()) {
      step_options(command == interface_command::up ? -1 : 1);
    } else if(at_home() || paused()) {
      step_home(command == interface_command::up ? -1 : 1);
    } else if(!page_choices().empty()) {
      step_choices(command == interface_command::up ? -1 : 1, true);
    } else {
      unsigned int const count{choice_count()};
      selection = (selection + (command == interface_command::up ? count - 1 : 1)) % count;
      if(shows_list()) numeric_input.clear();
      settle_list();
    }
    break;
  case interface_command::home:
    if(scrolls_text()) {
      scroll_text(-whole_text);
    } else if(reading) {
      scroll = 0;
    } else if(!page_choices().empty()) {
      selection = page_choices().front().index;
    } else {
      selection = 0;
      settle_list();
    }
    break;
  case interface_command::end:
    if(scrolls_text()) {
      scroll_text(whole_text);
    } else if(reading) {
      scroll_to(static_cast<unsigned int>(document_lines.size()));
    } else if(!page_choices().empty()) {
      selection = page_choices().back().index;
    } else {
      selection = choice_count() - 1;
      settle_list();
    }
    break;
  case interface_command::page_down:
    if(scrolls_text()) scroll_text(lay_out_text().rows - 1);
    else if(reading) scroll_to(scroll + visible_lines - 1);
    break;
  case interface_command::page_up:
    if(scrolls_text()) scroll_text(1 - lay_out_text().rows);
    else if(reading) scroll_to(scroll >= visible_lines - 1 ? scroll - visible_lines + 1 : 0);
    break;
  case interface_command::details:
    if(page == interface_page::records || page == interface_page::medals) detailed_records = !detailed_records;
    break;
  case interface_command::previous:
    if(page == interface_page::control_setup) attempt([this]{adjust_setting(-1);});
    if(shows_steps()) attempt([this]{step_training(-1);});
    choose_beside(-1);
    if(page == interface_page::missions || page == interface_page::mission) attempt([this]{choose_tab((shown_tab() + 3) % 4);});
    if(page == interface_page::new_theatre) {
      attempt([this]{
        choose_group(static_cast<world::theatre_group>((std::to_underlying(group) + 2) % 3));
        selection = 0;
      });
    }
    if(shows_control_tabs()) step_controls(-1);
    if(page == interface_page::help && help_index != 0) --help_index;
    break;
  case interface_command::next:
    if(may_fly_again()) attempt([this]{fly_again();});
    if(page == interface_page::control_setup) attempt([this]{adjust_setting(1);});
    if(shows_steps()) attempt([this]{step_training(1);});
    choose_beside(1);
    if(page == interface_page::missions || page == interface_page::mission) attempt([this]{choose_tab((shown_tab() + 1) % 4);});
    if(page == interface_page::new_theatre) {
      attempt([this]{
        choose_group(static_cast<world::theatre_group>((std::to_underlying(group) + 1) % 3));
        selection = 0;
      });
    }
    if(shows_control_tabs()) step_controls(1);
    if(page == interface_page::help || page == interface_page::story || page == interface_page::title) accept();
    break;
  case interface_command::cancel:
    switch(page) {
    case interface_page::control_setup:
      save_settings();
      navigate(interface_page::menu);
      break;
    case interface_page::bindings:
      binding_capture = false;
      navigate(return_page);
      break;
    case interface_page::radio:
      accept();
      break;
    case interface_page::ending:
      ending.reset();
      show_outcome(14);
      break;
    case interface_page::demonstrations:
      navigate(demonstrations_before);
      break;
    case interface_page::campaigns:
    case interface_page::leaving:
      navigate(menu_before);
      break;
    case interface_page::theatres:
    case interface_page::training:
      navigate(menu_before);
      break;
    case interface_page::missions:
    case interface_page::more:
      navigate(interface_page::menu);
      break;
    case interface_page::mission:
      focus(interface_page::missions);
      break;
    case interface_page::flight:
      ask_to_end_sortie();
      break;
    case interface_page::help:
      navigate(return_page);
      break;
    case interface_page::menu:
      if(session_running) {
        page = interface_page::flight;
      } else if(!on_phone()) {
        leave_game();
      }
      break;
    case interface_page::mission_briefing:
      prepared_launch.reset();
      navigate(interface_page::training);
      break;
    case interface_page::no_objectives:
    case interface_page::no_aircraft:
    case interface_page::starting_airfield:
      prepared_launch.reset();
      navigate(launch_before);
      break;
    case interface_page::airfield_information:
      navigate(interface_page::starting_airfield);
      break;
    case interface_page::pilots:
    case interface_page::pilot_name:
    case interface_page::pilot_delete:
    case interface_page::records:
    case interface_page::medals:
    case interface_page::pilot_resurrect:
      navigate(interface_page::roster);
      break;
    case interface_page::pilot_activate:
      selection = 1;
      accept();
      break;
    case interface_page::completed_theatre:
    case interface_page::new_theatre:
    case interface_page::open_theatre:
    case interface_page::theatre_delete:
    case interface_page::theatre_records:
      // A report's list is under it; a pilot's records may have left as much set.
      if(std::exchange(detailed_records, false) && page == interface_page::theatre_records && fills_screen(page)) break;
      navigate(interface_page::theatres);
      break;
    case interface_page::training_counts:
    case interface_page::training_wickedness:
      navigate(interface_page::training);
      break;
    case interface_page::training_value:
      feedback.clear();
      navigate(training_editor);
      break;
    case interface_page::score_delete:
    case interface_page::high_scores:
      navigate(interface_page::high_score_menu);
      break;
    case interface_page::score_delete_confirmation:
      navigate(interface_page::score_delete);
      break;
    case interface_page::menu_information:
      navigate(information_return);
      break;
    case interface_page::documentation:
      if(document_chapter != 0) {
        if(fills_screen(page)) selection = document_chapter - 1;
        document_chapter = 0;
        document(document_text("corncob.doc"), 0);
      } else {
        navigate(menu_before);
      }
      break;
    case interface_page::registration:
      navigate(settings.classic_menus ? interface_page::menu : information_return);
      break;
    case interface_page::unavailable_pilot:
      accept();
      break;
    case interface_page::resurrect_activate:
      leave_inactive();
      break;
    case interface_page::campaign_victory:
    case interface_page::post_mission_report:
    case interface_page::career_announcement:
    case interface_page::sortie_summary:
      accept();
      break;
    case interface_page::notice:
      accept();
      break;
    case interface_page::title:
    case interface_page::story:
      title.reset();
      navigate(std::exchange(title_before, interface_page::menu));
      break;
    case interface_page::boss:
      leave_boss();
      break;
    case interface_page::current_score:
    case interface_page::quit_confirmation:
      page = interface_page::flight;
      break;
    case interface_page::outcome:
      return_home();
      break;
    default:
      navigate(menu_before);
      break;
    }
    break;
  case interface_command::help:
    if(page != interface_page::bindings) {
      // The controls' own notice leads back to them, and they to where they did before it.
      if(page != interface_page::notice || notice_before != interface_page::bindings) {
        return_page = page;
        choose_touch_tab();
      }
      navigate(interface_page::bindings);
    }
    break;
  }
}
void front_end::begin_ending(graphics::indexed_framebuffer const &backdrop, std::array<render::rgba_pixel, 16> const &colours) {
  /// Preserve the final sortie page while the single executable performs the original SRATS handoff
  ending.emplace(backdrop, colours);
  page = interface_page::ending;
}
void front_end::advance(double const seconds) {
  /// Helper animations continue on wall time while flight state remains stopped
  if(page == interface_page::story) {
    double constexpr palette_steps_per_second{40.0};
    double constexpr maximum_intensity{16.0};
    story_intensity = std::clamp(story_intensity + seconds * palette_steps_per_second * (advancing_story ? -1.0 : 1.0), 0.0, maximum_intensity);
    if(advancing_story && story_intensity == 0.0) {
      advancing_story = false;
      if(++story_index == stories.size()) {
        title.emplace(assets);
        page = interface_page::title;
      }
    }
  }
  if(page == interface_page::title) title->advance(seconds);
  if(page == interface_page::ending) {
    ending->advance(seconds);
    if(ending->finished()) {
      ending.reset();
      show_outcome(14);
    }
  }
}
void front_end::show_radio(resources::radio_notice const notice, render::framebuffer const &backdrop, bool const enter_map) {
  /// Preserve the original warning layout while showing the current bindings.
  radio = resources::read_radio_message(notice);
  auto label{[&](control_id const id){
    auto const found{std::ranges::find(settings.bindings, id, &control_binding::id)};
    return found == settings.bindings.end() ? std::string{"Unbound"} : binding_name(*found);
  }};
  if(notice == resources::radio_notice::ground_steering) {
    radio->lines[1].text = "  Rudder: " + label(control_id::rudder_left) + " / " + label(control_id::rudder_right);
    radio->lines[2].text = "  Brakes: " + label(control_id::brakes);
    radio->lines[3].text = "  Hold the brake control until the aircraft stops.";
  } else if(notice == resources::radio_notice::low_altitude) {
    radio->lines[4].text = "  Pull up: " + label(control_id::pitch_up);
  } else if(notice == resources::radio_notice::leave_on_foot) {
    radio->lines[1].text = "  Call rescue: " + label(control_id::rescue);
  } else if(notice == resources::radio_notice::training) {
    radio->lines[1].text = "    F4: current control bindings";
  } else if(notice == resources::radio_notice::parked_saucer) {
    radio->lines[4].text += label(control_id::charge);
    radio->lines[5].text += label(control_id::detonate);
  }
  if(on_phone()) say_on_touch(notice);

  radio_backdrop = backdrop;
  map_after_radio = enter_map;
  ++radio_messages;
  page = interface_page::radio;
}
void front_end::say_on_touch(resources::radio_notice const notice) {
  /// In the same box, with the names of what is on the screen and what goes on from it. The rows are the font's 14 lines high
  int constexpr height{14};
  auto &lines{radio->lines};
  auto const &box{radio->background};
  int const first{(box.top + height - 1) / height};
  int const past{(box.top + box.height) / height};
  int const column{lines.front().column};
  if(auto const words{touch.radio.find(notice)}; words != touch.radio.end()) {
    lines.clear();
    for(auto const &line : words->second) lines.push_back({.column{column}, .row{first + static_cast<int>(lines.size())}, .text{line}});
  }
  std::string_view constexpr going_on{"Tap to continue"};
  int const up{std::max(0, lines.back().row + 2 - past)};
  for(auto &line : lines) line.row -= up;
  int const spare{(past - 2 - lines.back().row) / 2};                          // Left over beneath, shared with above.
  for(auto &line : lines) line.row += std::max(0, spare - (lines.front().row - first));
  lines.push_back({.column{(box.left + box.width / 2) / 8 - static_cast<int>(going_on.size()) / 2}, .row{lines.back().row + 1}, .text{going_on}});
}
void front_end::leave_sortie() {
  /// The flight session has already applied the original one-time Escape warning rule
  pending_finish = true;
}
void front_end::abort_sortie() {
  /// Control-C is a distinct original exit path with the abort result bit and no awarded score
  pending_abort = true;
  pending_finish = true;
}
bool front_end::take_abort() {
  /// Consume abort status alongside the single finalization request
  return std::exchange(pending_abort, false);
}
bool front_end::take_map() {
  /// Map instructions return to the original retained session before entering its independent observer loop
  return std::exchange(pending_map, false);
}
void front_end::show_menu(world::theatre const *const flown_over, sortie_statistics const &so_far) {
  /// The native helper flow can return to a retained flight without recreating its world
  if(page == interface_page::flight) session_running = true;
  flight_aim.clear();
  ending_score.clear();
  if(flown_over && !unscored()) {
    auto const left{resources::survey_airfield(*flown_over, world::airfield_count).objectives};
    bool const saucer{flown_over->training && std::ranges::any_of(flown_over->objects, [](auto const &object){
      return object.type == world::object_type::objective_saucer && object.has(world::object_flag::present) && !object.has(world::object_flag::objective_complete);
    })};
    flight_aim = flown_over->slalom ? "Pass the six markers in turn, left and right." : left == 0 ? "No objectives left. Fly home and land." : saucer ? "Destroy the flying saucer." : std::format("{} objective{} left", left, left == 1 ? "" : "s");
    // The same flight brought home and landed scores up to 25 times as much, in another aircraft too, unless its pilot's end
    // has settled it.
    auto landed{so_far};
    landed.mark(sortie_status::home);
    landed.mark(sortie_status::landed);
    auto const now{calculate_score(so_far, score_context::campaign)};
    auto const then{calculate_score(landed, score_context::campaign)};
    bool const over{so_far.has(sortie_status::killed) || so_far.has(sortie_status::captured) || so_far.has(sortie_status::rescued)};
    ending_score = flown_over->slalom ? "No score is kept." : so_far.has(sortie_status::invincible) ? "You fly invincible, so no score is kept."
      : then > now && !over ? std::format("It scores {} now. Landed at home first, it would score {}.", now, then) : std::format("It scores {}.", now);
  }
  page = menu_before = interface_page::menu;
  selection = 0;
}
void front_end::finish_editing() {
  session_running = false;
  sync_pilot();
  navigate(interface_page::theatres);
  // A pause has led back to its own menu. The original menus, chosen during it, have no More to come back to.
  menu_before = settings.classic_menus ? interface_page::menu : flight_before;
}
void front_end::finish_two_players() {
  /// Two players' game leaves no result, score or saved theatre behind
  session_running = false;
  pending_finish = pending_abort = false;
  // Back to the choice that started it, the last of its menu, to play again. The main menu's own is still to fly again.
  remembered_selection.erase(interface_page::menu);
  navigate(settings.classic_menus ? interface_page::menu : interface_page::more);
  selection = choice_count() - 1;
}
void front_end::begin_flight() {
  /// A newly created native session owns the selected theatre until its sortie ends
  session_running = true;
  page = interface_page::flight;
  flight_before = menu_before;
}
void front_end::show_flight_help() {
  if(page == interface_page::bindings) return;
  return_page = page;
  session_running = true;
  choose_touch_tab();
  navigate(interface_page::bindings);
}
void front_end::ask_to_end_sortie() {
  /// Escape requires a deliberate confirmation and keeps the current flight available on cancellation
  if(page == interface_page::flight) ending_score.clear();                     // Asked of no pause, which would have told.
  session_running = true;
  page = interface_page::quit_confirmation;
  selection = 1;
}
void front_end::show_outcome(unsigned int const index) {
  /// Outcome selection comes from sortie state; rendering retains the original stored composition
  outcome_index = std::min(index, static_cast<unsigned int>(outcomes.size() - 1));
  page = interface_page::outcome;
}
void front_end::draw_menu(graphics::interface_canvas &canvas, graphics::menu_canvas &screen, std::string_view const title, std::span<std::string_view const> const choices) const {
  /// Retain a simple BIOS-font interface, with selection and instructions visible at the same time
  screen.clear();
  screen.name(title);
  canvas.rectangle(4, 20, 636, 392, blue);
  canvas.box(0, 16, 640, 396, yellow);
  canvas.box(2, 18, 638, 394, white);
  canvas.rectangle(168, 0, 464, 76, blue);
  canvas.box(172, 4, 460, 72, white);
  screen.text_at(272, 12, "Corncob 3D", white);
  screen.text_at(316 - static_cast<int>(title.size()) * 4, 44, title, grey);
  if(!choices.empty()) {
    screen.text_at(80, 92, page == interface_page::training || page == interface_page::control_setup
      ? "Left/Right changes values; Enter selects" : "Use arrow keys and Enter to choose an action:", {85, 255, 255});
  }
  unsigned int const first{selection < 8 ? 0 : selection - 7};
  for(unsigned int n{first}; n < choices.size() && n < first + 8; ++n) {
    int const y{112 + static_cast<int>(n - first) * 24};
    if(n == selection) canvas.rectangle(96, y, 600, y + 16, {0, 0, 85});
    screen.text_at(112, y, choices[n], n == selection ? yellow : grey);
    spots.push_back({.left{112}, .top{y - 4}, .right{600}, .bottom{y + 20}, .act{n}});
  }
  if(!feedback.empty()) screen.text_at(24, 316, feedback.substr(0, 74), yellow);
  screen.text_at(72, 348, "Arrows select   Enter accepts   Esc returns", grey);
  screen.text_at(72, 368, "F4: flight controls and help", grey);
}
void front_end::render(render::framebuffer &target) const {
  /// Menus and helper-program artwork share the native window but retain their original video-mode pixel sizes
  shown_name.clear();
  said.clear();
  spots.clear();
  letters.reset();
  drawn = acted;
  drawn_page = page;
  if(page == interface_page::radio) {
    target = radio_backdrop;
    for(auto const &line : radio->lines) said += line.text + '\n';
    auto draw_message{[&](render::framebuffer &image){
      graphics::interface_canvas canvas{image, assets.file("font14.bin"), 14};
      auto fill{[&](resources::message_box const &box, render::rgba_pixel const colour){canvas.rectangle(box.left, box.top, box.left + box.width, box.top + box.height, colour);}};
      fill(radio->border, {170, 0, 0});
      fill(radio->background, {0, 0, 0});
      for(auto const &line : radio->lines) {
        auto const columns{static_cast<unsigned int>(std::max(0, (radio->background.left + radio->background.width - line.column * 8) / 8))};
        canvas.text(line.column * 8, line.row * 14, std::string_view{line.text}.substr(0, columns), grey);
      }
    }};
    if(target.width == render::screen_layout::width && target.height == render::screen_layout::height) {
      draw_message(target);
    } else {
      // Adapt the message alone; changing the backdrop's dimensions would change its displayed integer scale.
      render::framebuffer message;
      draw_message(message);
      auto const &box{radio->border};
      for(unsigned int y{0}; y != target.height; ++y) {
        for(unsigned int x{0}; x != target.width; ++x) {
          int const source_x{static_cast<int>(x * message.width / target.width)};
          int const source_y{static_cast<int>(y * message.height / target.height)};
          if(source_x < box.left || source_x >= box.left + box.width || source_y < box.top || source_y >= box.top + box.height) continue;
          target.pixels[y * target.width + x] = message.pixels[static_cast<unsigned int>(source_y) * message.width + static_cast<unsigned int>(source_x)];
        }
      }
    }
    return;
  }
  if(page == interface_page::ending) {
    ending->render(target);
    return;
  }
  if(page == interface_page::briefing && fills_screen()) {
    render_briefing(target);
    return;
  }
  if(page == interface_page::briefing) {
    letters = tower.render(target, assets.file("font16.bin"));
    if(tower.lines().empty()) return;                                          // That page has no footer.
    auto const footer{tower.footer()};
    int const column{1 + static_cast<int>((tower_briefing::line_width + 1 - footer.size()) / 2)};
    std::string_view constexpr choosing{"<CR> to select"};
    spot_words(column, 23, footer, footer.contains(choosing) ? choosing : footer, interface_command::accept);
    spot_words(column, 23, footer, "<esc> to cancel", interface_command::cancel);
    return;
  }
  if(page == interface_page::boss) {
    graphics::interface_canvas canvas{target, assets.file("font16.bin"), 16, 640, 400};
    canvas.clear();
    auto text{std::string{assets.text("boss.txt")}};
    if(auto const end{text.find('$')}; end != std::string::npos) text.resize(end);
    canvas.text(0, 0, text, grey);
    return;
  }
  if(page == interface_page::story) {
    graphics::draw_presentation(target, assets, stories.at(story_index));
    unsigned int const intensity{static_cast<unsigned int>(story_intensity)};
    if(intensity < 16) {
      auto channel{[intensity](uint8_t const value){
        unsigned int const dac{(value >> 2) * intensity / 16};
        return static_cast<uint8_t>((dac << 2) | (dac >> 4));
      }};
      for(auto &pixel : target.pixels) {
        pixel = {
          .red{channel(pixel.red)},
          .green{channel(pixel.green)},
          .blue{channel(pixel.blue)},
        };
      }
    }
    return;
  }
  if(page == interface_page::outcome) {
    graphics::draw_presentation(target, campaign_assets(), outcomes.at(outcome_index));
    return;
  }
  if(page == interface_page::help) {
    resources::draw_cockpit_preview(help_screens.at(help_index), target);
    target.width = 640;
    target.height = 350;
    return;
  }
  if(page == interface_page::title) {
    title->render(target);
    return;
  }
  if(at_home()) {
    render_home(target);
  } else if(paused()) {
    render_paused(target);
  } else if(page == interface_page::quit_confirmation && fills_screen()) {
    render_ending_sortie(target);
  } else if(page == interface_page::more) {
    render_more(target);
  } else if(page == interface_page::leaving) {
    render_leaving(target);
  } else if(grouped_options()) {
    render_options(target);
  } else if(fills_screen(page)) {
    switch(page) {
    case interface_page::bindings:
      render_controls(target);
      break;
    case interface_page::current_score:
      render_current_score(target);
      break;
    case interface_page::sortie_summary:
      render_sortie_report(target);
      break;
    case interface_page::career_announcement:
      render_announcement(target);
      break;
    case interface_page::post_mission_report:
      render_career_report(target);
      break;
    case interface_page::campaign_victory:
      render_victory(target);
      break;
    default:
      render_between(target);
      break;
    }
  } else if(fills_screen()) {
    render_notice(target);
  } else {
    render_menus(target);
  }
}
unsigned int front_end::choice_count() const {
  /// Counts describe the original selectable entries, excluding status text and panel decorations
  switch(page) {
  case interface_page::menu:
    return session_running ? 4 : at_home() ? 5 : two_player_pad ? 12 : 11;
  case interface_page::more:
    return more_choices + (two_player_pad ? 1 : 0);
  case interface_page::leaving:
    return 2;
  case interface_page::roster:
    return 9;
  case interface_page::theatres:
    return 10;
  case interface_page::missions:
    return training_tab ? 1 : static_cast<unsigned int>(mission_choices.size());
  case interface_page::mission:
    return training_tab ? 2 : 3;
  case interface_page::training:
    return 7;
  case interface_page::control_setup:
    return settings.classic_menus ? 34 : static_cast<unsigned int>(options_in(options_group).size());
  case interface_page::bindings:
    return shows_keys() ? static_cast<unsigned int>(settings.bindings.size()) + 2 : 1;
  case interface_page::training_counts:
  case interface_page::training_wickedness:
    return shows_steps() ? 3 : 4;
  case interface_page::documentation:
    return shows_list() ? static_cast<unsigned int>(chapters().size()) : 1;
  case interface_page::campaigns:
    return 9;
  case interface_page::demonstrations:
    return 4;
  case interface_page::starting_airfield:
    return prepared_world && world::multiple_airfields(*prepared_world) ? 9 : 1;
  case interface_page::new_theatre:
    return static_cast<unsigned int>(world::theatres(group).size());
  case interface_page::open_theatre:
  case interface_page::theatre_delete:
  case interface_page::theatre_records:
    return std::max(1u, static_cast<unsigned int>(saved_theatres.size()));
  case interface_page::high_score_menu:
    return 6;
  case interface_page::score_delete:
    return 5;
  case interface_page::pilot_activate:
  case interface_page::quit_confirmation:
    return 2;
  case interface_page::pilots:
    return std::max(1u, static_cast<unsigned int>(campaign.pilots().size()));
  default:
    return 1;
  }
}
audio::music_cue front_end::music() const noexcept {
  /// The DOS launcher plays music; flight, its helper pages and the original outcome/ending sequences do not
  if(!music_on || session_running || page == interface_page::ending || page == interface_page::outcome || page == interface_page::story) {
    return audio::music_cue::silent;
  }
  // The title's music is the one drawn: the opening shows the Earth title even when the campaign chosen last is restored.
  if(page == interface_page::title) return title && title->shows_expansion() ? audio::music_cue::other_title : audio::music_cue::title;
  return campaign.current_campaign() == world::campaign_id::other_worlds ? audio::music_cue::other_menus : audio::music_cue::menus;
}
preferences &front_end::options() noexcept {
  return settings;
}
void front_end::set_renderer_problem(std::string reason) {
  renderer_problem = std::move(reason);
}
void front_end::set_joystick_found(bool const found) noexcept {
  joystick_found = found;
}
void front_end::offer_two_players(bool const controller_connected) noexcept {
  two_player_pad = controller_connected;
}
void front_end::set_fullscreen(bool const enabled) {
  ++acted;
  settings.fullscreen = enabled;
  try {
    save_settings();
  } catch(std::exception const &error) {
    notice(error.what());
  }
}
void front_end::save_settings() {
  settings.save(campaign.root_directory() / "redux.cfg");
}
bool front_end::capturing_binding() const noexcept {
  return binding_capture;
}
bool front_end::bind_input(int const key, int const mouse) {
  if(!binding_capture || (key < 0 && mouse < 0)) return false;
  ++acted;
  binding_capture = false;
  if(key >= 290 && key <= 293) {
    notice(std::string{reserved_keys});
    return true;
  }
  if(key == 256) return true;                                                  // Escape cancels capture.
  auto &binding{settings.bindings.at(selection)};
  bool const clear{key == 259 || key == 261};
  if(!clear) {
    for(auto &other : settings.bindings) {
      if(other.id == binding.id || !other.meets(binding)) continue;
      if(key >= 0) {
        if(other.key == key) other.key = -1;
        if(other.alternate == key) other.alternate = -1;
      }
      if(mouse >= 0 && other.mouse == mouse) other.mouse = -1;
    }
  }
  if(clear) {
    binding.key = binding.alternate = binding.mouse = -1;
  } else if(mouse >= 0) {
    binding.mouse = mouse;
  } else {
    binding.key = key;
    binding.alternate = -1;
  }
  try {
    save_settings();
  } catch(std::exception const &error) {
    notice(error.what());
  }
  return true;
}
void front_end::choose_beside(int const by) {
  /// Left and right between the boxes beside each other on the main menu, the columns, and the two answers. Nothing is beside
  /// the box for two players, under both columns
  int const count{static_cast<int>(choice_count())};
  if(paused() && (selection == 1 || selection == 2)) selection = 3 - selection;
  if(at_home() && selection != 0) selection = selection % 2 == 0 ? selection - 1 : selection + 1;
  if(page == interface_page::leaving) selection = static_cast<unsigned int>((static_cast<int>(selection) + count + by) % count);
  if(auto const choices{page_choices()}; choices.size() > 4) {
    int const at{static_cast<int>(std::ranges::find(choices, selection, &page_choice::index) - choices.begin())};
    int const rows{static_cast<int>(choices.size() + 1) / 2};
    if(int const beside{at < rows ? at + rows : at - rows}; beside < static_cast<int>(choices.size())) selection = choices[static_cast<size_t>(beside)].index;
  }
  if(page == interface_page::more && selection < more_choices) selection = (selection + (by < 0 ? more_choices - more_rows() : more_rows())) % more_choices;
}
void front_end::adjust_setting(int const direction) {
  switch(chosen_option()) {
  case 1:
    controls.joystick_device = controls.joystick_device == -2 ? -1 : -2;
    campaign.keyboard_control(controls.joystick_device == -2);
    break;
  case 2:
    controls.beginner_flight = !controls.beginner_flight;
    campaign.beginner_flight(controls.beginner_flight);
    break;
  case 3:
    settings.scene.horizontal_fov = std::clamp(settings.scene.horizontal_fov + direction * 2, graphics::scene_settings::minimum_fov, graphics::scene_settings::maximum_fov);
    break;
  case 4:
    settings.scene.draw_distance = std::max(0.0, settings.scene.draw_distance + direction * 5);
    break;
  case 5:
    settings.scene.ground_points = static_cast<unsigned int>(std::clamp(static_cast<int>(settings.scene.ground_points) + direction * static_cast<int>(graphics::scene_settings::original_ground_points), 0, static_cast<int>(graphics::scene_settings::maximum_ground_points)));
    break;
  case 6:
    {
    std::array<render::video_size, 6> constexpr sizes{{{640, 350}, {960, 540}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}}};
    int index{-1};
    if(!settings.window_resolution) {
      for(unsigned int n{0}; n < sizes.size(); ++n) {
        if(sizes[n].width == settings.scene.resolution.width && sizes[n].height == settings.scene.resolution.height) index = static_cast<int>(n);
      }
    }
    index += direction;
    if(index > 5) index = -1;
    if(index < -1) index = 5;
    settings.window_resolution = index == -1;
    if(index >= 0) settings.scene.resolution = sizes[static_cast<unsigned int>(index)];
  }
    break;
  case 7:
    settings.mouse_sensitivity = std::clamp(settings.mouse_sensitivity + direction * 2, 1.0, 200.0);
    break;
  case 8:
    settings.invert_mouse = !settings.invert_mouse;
    break;
  case 9:
    settings.scene.ground_range = std::clamp(settings.scene.ground_range * (direction > 0 ? 2.0 : 0.5), graphics::scene_settings::minimum_ground_range, graphics::scene_settings::maximum_ground_range);
    break;
  case 10:
    settings.scene.gunsight_size = std::clamp(settings.scene.gunsight_size + direction * 0.25, graphics::scene_settings::minimum_gunsight_size, graphics::scene_settings::maximum_gunsight_size);
    break;
  case 11:
    settings.music_volume = std::clamp(settings.music_volume + direction * 5, 0.0, 100.0);
    break;
  case 12:
    settings.effects_volume = std::clamp(settings.effects_volume + direction * 5, 0.0, 100.0);
    break;
  case 13:
    settings.fullscreen = !settings.fullscreen;
    break;
  case 14:
    settings.sustained_fire = !settings.sustained_fire;
    break;
  case 15:
    settings.choose(look_id::building_shadows, !settings.scene.building_shadows);
    break;
  case 16:
    settings.choose(look_id::sharp_instruments, !settings.scene.sharp_instruments);
    break;
  case 17:
    settings.choose(look_id::clouds, !settings.scene.clouds);
    break;
  case 18:
    settings.choose(look_id::time_of_day_skies, !settings.scene.time_of_day_skies);
    break;
  case 19:
    settings.choose(look_id::prop_vapour, !settings.scene.prop_vapour);
    break;
  case 20:
    settings.choose(look_id::dust_smoke, !settings.scene.dust_smoke);
    break;
  case 21:
    settings.choose(look_id::ground_texture, !settings.scene.ground_texture);
    break;
  case 22:
    settings.scene.chase_hud = !settings.scene.chase_hud;
    break;
  case 23:
    switch_menus();
    break;
  case 24:
    settings.choose(look_id::living_people, !settings.scene.living_people);
    break;
  case 25:
    settings.choose(look_id::glow, !settings.scene.glow);
    break;
  case 26:
    settings.choose(look_id::smooth_edges, !settings.scene.smooth_edges);
    break;
  case 27:
    settings.choose(look_id::haze, !settings.scene.haze);
    break;
  case 28:
    settings.choose(look_id::sun_lighting, !settings.scene.sun_lighting);
    break;
  case 29:
    settings.choose(look_id::runway_detail, !settings.scene.runway_detail);
    break;
  case 30:
    settings.choose(look_id::aircraft_shadows, !settings.scene.aircraft_shadows);
    break;
  case 31:
    settings.scene.renderer = settings.scene.renderer == graphics::renderer_kind::gpu ? graphics::renderer_kind::cpu : graphics::renderer_kind::gpu;
    break;
  case 32:
    settings.choose(look_id::replacement_models, !settings.scene.replacement_models);
    break;
  case 34:
    toggle_music();                                                            // Kept with the career, not the settings.
    return;
  default:
    return;
  }
  save_settings();
}
unsigned int front_end::visible_choices() const {
  /// As the pages draw them; a page that isn't here shows its whole list
  if(shows_list()) return static_cast<unsigned int>(lay_out_list().rows);
  switch(page) {
  case interface_page::control_setup:
    return settings.classic_menus ? 19 : static_cast<unsigned int>(lay_out_list().rows);
  case interface_page::pilots:
    return 14;
  case interface_page::bindings:
    return settings.classic_menus ? 12 : shows_keys() ? static_cast<unsigned int>(lay_out_keys().rows) : 1;
  case interface_page::new_theatre:
  case interface_page::open_theatre:
  case interface_page::theatre_delete:
  case interface_page::theatre_records:
    return 6;
  default:
    return choice_count();
  }
}
unsigned int front_end::list_length() const {
  /// The controls' last two choices stand below their list
  return page == interface_page::bindings && shows_keys() ? static_cast<unsigned int>(settings.bindings.size())
    : page == interface_page::mission ? (training_tab ? 1 : static_cast<unsigned int>(mission_choices.size())) : choice_count();
}
unsigned int front_end::first_shown() const {
  /// The arrows keep their selection at the foot of a list, and turn the controls by the page; once dragged or tapped, a
  /// list moves only as far as shows its selection, so that what a finger is on stays there
  unsigned int const shown{visible_choices()};
  unsigned int const length{list_length()};
  unsigned int const chosen{page == interface_page::mission ? chosen_mission() : selection};
  unsigned int const foot{chosen < shown ? 0 : chosen - shown + 1};
  if(list_top) return chosen >= length ? *list_top : std::clamp(*list_top, foot, chosen);
  return page == interface_page::bindings ? std::min(selection, length - 1) / shown * shown : foot;
}
void front_end::spot_rows(int const column, int const row, int const right, unsigned int const count, unsigned int const first, menu_spot::tapped const answer) const {
  /// The whole width of the list answers, as its choices are short and the iPhone's buttons cover some of their starts
  for(unsigned int n{0}; n != count; ++n) {
    int const top{(row + static_cast<int>(n)) * 16};
    spots.push_back({.left{column * 8}, .top{top}, .right{(right + 1) * 8}, .bottom{top + 16}, .act{first + n}, .answer{answer}});
  }
}
void front_end::spot_words(int const column, int const row, std::string_view const line, std::string_view const words, decltype(menu_spot::act) const act) const {
  auto const at{line.find(words)};
  if(at == std::string_view::npos) return;
  int const left{(column + static_cast<int>(at)) * 8};
  spots.push_back({.left{left}, .top{row * 16}, .right{left + static_cast<int>(words.size()) * 8}, .bottom{(row + 1) * 16}, .act{act}});
}
bool front_end::reporting() const noexcept {
  return page == interface_page::sortie_summary || page == interface_page::career_announcement || page == interface_page::post_mission_report;
}
bool front_end::may_fly_again() const noexcept {
  return reporting() && offers_again && !settings.classic_menus;
}
bool front_end::any_key_continues() const {
  switch(page) {
  case interface_page::title:
  case interface_page::ending:
  case interface_page::story:
  case interface_page::outcome:
  case interface_page::sortie_summary:
  case interface_page::career_announcement:
  case interface_page::post_mission_report:
  case interface_page::campaign_victory:
  case interface_page::high_scores:
  case interface_page::notice:
  case interface_page::current_score:
  case interface_page::radio:
  case interface_page::boss:
  case interface_page::help:
    return true;
  case interface_page::briefing:
    return tower.lines().empty();
  case interface_page::unavailable_pilot:
    // Asked nothing, as of a pilot in the stockade or in no need of resurrection.
    return !campaign.pilots()[pilot_index].unavailable();
  default:
    return false;
  }
}
std::string name_of(menu_spot const &spot) {
  if(auto const *const choice{std::get_if<unsigned int>(&spot.act)}) return std::to_string(*choice);
  if(auto const *const letter{std::get_if<char>(&spot.act)}) return *letter == ' ' ? "space" : std::string{*letter};
  if(auto const *const step{std::get_if<menu_step>(&spot.act)}) return std::to_string(step->choice) + (step->by < 0 ? "-" : "+");
  switch(std::get<interface_command>(spot.act)) {
  case interface_command::accept:
    return "enter";
  case interface_command::cancel:
    return "escape";
  case interface_command::details:
    return "insert";
  case interface_command::up:
    return "up";
  case interface_command::down:
    return "down";
  case interface_command::previous:
    return "left";
  case interface_command::any_key:
    return "any";
  default:
    return "right";
  }
}
std::optional<std::string> front_end::tap(double const x, double const y, double const held, bool const may_end) {
  /// On an original page a place between things to tap goes to the nearest, if that is near, and one where two meet to the one
  /// it starts. Other words beside one do nothing, so that a tap on a question isn't its answer. A page of buttons, which has no
  /// such words, takes a tap only on them
  if((binding_capture && !on_phone()) || pending_launch || page == interface_page::flight || !shown_as_drawn()) return std::nullopt;
  double const near{any_key_continues() || letters.none() ? 0.5 : 8.0};        // Beside what else there is to tap, any key goes on.
  menu_spot const *nearest{nullptr};
  double distance{near * near};
  for(auto const &spot : spots) {
    if(x >= spot.left && x < spot.right && y >= spot.top && y < spot.bottom) {
      nearest = &spot;
      break;
    }
    double const across{std::max({spot.left - x, 0.0, x - spot.right})};
    double const down{std::max({spot.top - y, 0.0, y - spot.bottom})};
    if(double const away{across * across + down * down}; away < distance && !on_words(x, y)) {
      nearest = &spot;
      distance = away;
    }
  }
  if(!nearest) {
    if(!any_key_continues()) return std::nullopt;
    command(interface_command::accept);
    return "any";
  }
  auto const [act, answer]{std::pair{nearest->act, nearest->answer}};
  bool const for_good{ends_for_good(act)};
  if(((for_good || answer == menu_spot::tapped::acts_if_brief) && held > longest_tap) || (for_good && !may_end)) return std::nullopt;
  auto const name{name_of(*nearest)};
  ++acted;
  if(std::exchange(binding_capture, false)) {
    // A finger leaves the control as it was. On that control or Back it does no more.
    if(act == decltype(act){selection} || act == decltype(act){interface_command::cancel}) return name;
  }
  if(auto const *const choice{std::get_if<unsigned int>(&act)}) {
    if(page == interface_page::mission) focus(interface_page::missions);
    bool const shown{selection == *choice};
    list_top = first_shown();
    selection = *choice;
    if(answer == menu_spot::tapped::acts || answer == menu_spot::tapped::acts_if_brief || (answer == menu_spot::tapped::shows_first && shown)) accept();
  } else if(auto const *const letter{std::get_if<char>(&act)}) {
    character(static_cast<unsigned char>(*letter));
  } else if(auto const *const step{std::get_if<menu_step>(&act)}) {
    list_top = first_shown();
    selection = step->choice;
    attempt([&]{shows_steps() ? step_training(step->by) : adjust_setting(step->by);});
  } else {
    command(std::get<interface_command>(act));
  }
  return name;
}
std::span<menu_spot const> front_end::tappable() const noexcept {
  return shown_as_drawn() ? std::span<menu_spot const>{spots} : std::span<menu_spot const>{};
}
void front_end::let_end(bool const ready) noexcept {
  end_ready = ready;
}
bool front_end::deletes_unasked() const {
  /// The original's list deletes a world with objectives left without a question. The new one asks about every world, as a
  /// finger's tap is no surer of those
  return page == interface_page::theatre_delete && !fills_screen(page) && selection < saved_theatres.size() && saved_theatres[selection].objectives_remaining != 0;
}
bool front_end::ends_for_good(decltype(menu_spot::act) const &act) const {
  /// What can't be undone: to end, to delete, or to bring back from the dead, as the answer on the pages that ask, and on the
  /// one list that doesn't
  using answer = decltype(menu_spot::act);
  switch(page) {
  case interface_page::quit_confirmation:
    return act == answer{0u};
  case interface_page::pilot_delete:
  case interface_page::pilot_resurrect:
  case interface_page::score_delete_confirmation:
    return act == answer{interface_command::accept};
  case interface_page::theatre_delete:
    return act == answer{interface_command::accept} && deletes_unasked();
  case interface_page::completed_theatre:
  case interface_page::unavailable_pilot:
    return act == answer{'y'};
  default:
    return false;
  }
}
unsigned int front_end::current_part() const noexcept {
  switch(page) {
  case interface_page::story:
    return story_index;
  case interface_page::career_announcement:
    return announcement_index;
  case interface_page::documentation:
    return document_chapter;
  case interface_page::help:
    return help_index;
  case interface_page::theatre_records:
    return detailed_records ? 1 : 0;                                           // The report covers the list.
  case interface_page::radio:
    return radio_messages;
  case interface_page::notice:
    return notices;
  default:
    return 0;
  }
}
unsigned int front_end::acts() const noexcept {
  return acted;
}
int front_end::drag(int const rows) {
  if(binding_capture || rows == 0) return 0;
  if(page == interface_page::theatre_records && detailed_records) return 0;    // The report covers the list.
  ++acted;
  auto moved{[](unsigned int const from, unsigned int const to){return std::abs(static_cast<int>(to) - static_cast<int>(from));}};
  if(scrolls_text()) {
    auto const from{first_line()};
    scroll_text(rows);
    return moved(from, first_line());
  } else if(page == interface_page::briefing) {
    auto const from{tower.first_line()};
    tower.move(rows);
    return moved(from, tower.first_line());
  } else if(reads_document()) {
    auto const from{scroll};
    for(int n{0}; n < std::abs(rows); ++n) command(rows < 0 ? interface_command::up : interface_command::down);
    return moved(from, scroll);
  } else if(int const length{static_cast<int>(list_length())}, shown{static_cast<int>(visible_choices())}; length > shown) {
    // The selection stays, unless it would leave what shows.
    int const from{static_cast<int>(first_shown())};
    int const top{std::clamp(from + rows, 0, std::max(from, length - shown))};
    if(page == interface_page::mission) {
      if(top == from) return 0;
      focus(interface_page::missions);
    }
    list_top = static_cast<unsigned int>(top);
    if(static_cast<int>(selection) < length) selection = static_cast<unsigned int>(std::clamp(static_cast<int>(selection), top, std::min(top + shown, length) - 1));
    return std::abs(top - from);
  }
  return 0;
}
void front_end::wheel(int const steps) {
  // Wheel motion stops at list ends; keyboard navigation retains wraparound.
  if(binding_capture || steps == 0) return;
  ++acted;
  if(page == interface_page::mission) focus(interface_page::missions);
  if(page == interface_page::briefing) {
    move_briefing(steps * 3);
    return;
  }
  if(scrolls_text()) {
    scroll_text(page == interface_page::bindings ? steps : steps * 3);
    return;
  }
  if(!page_choices().empty()) {
    step_choices(steps, false);
  } else if(reads_document()) {
    for(int n{0}; n < std::abs(steps) * 3; ++n) command(steps < 0 ? interface_command::up : interface_command::down);
  } else if(choice_count() > 1 && page != interface_page::pilot_activate) {    // A question's selection, or its answer, isn't seen.
    selection = static_cast<unsigned int>(std::clamp(static_cast<int>(selection) + steps, 0, static_cast<int>(choice_count()) - 1));
    settle_list();
  }
}
void front_end::settle_list() {
  /// Once the keys or the wheel move the selection, a dragged list stays where that left it, and a choice under it shows its
  /// end
  if(selection >= list_length()) {
    list_top.reset();
  } else if(list_top) {
    list_top = first_shown();
  }
}
bool front_end::shown_as_drawn() const noexcept {
  return drawn == acted && drawn_page == page;
}
bool front_end::on_words(double const x, double const y) const {
  /// As the page last showed them
  using graphics::menu_canvas;
  if(x < 0 || y < 0 || x >= menu_canvas::columns * 8 || y >= menu_canvas::rows * 16) return false;
  return letters[static_cast<unsigned int>(y) / 16 * menu_canvas::columns + static_cast<unsigned int>(x) / 8];
}
void front_end::override_flight_model(bool const beginner) noexcept {
  controls.beginner_flight = beginner;
}
control_setup const &front_end::flight_controls() const noexcept {
  /// New sessions and platform polling consume the same settings shown by the front end
  return controls;
}
void front_end::show_intelligence(world::theatre const &world, unsigned int const airfield, bool const aboard) {
  /// F2 and walking into a tower run the same original helper, retaining its form-feed sections and visible mission selection
  tower = tower_briefing{world.briefing, airfield};
  pending_relocation.reset();
  session_running = true;
  page = interface_page::briefing;
  scroll = 0;
  may_start = aboard;
  write_briefing();
  choose_start();
}
void front_end::move_briefing(int const lines) {
  if(scrolls_text()) scroll_text(lines);
  else tower.move(lines);
}
void front_end::show_boss() {
  /// F1 retains the original deliberately uninteresting DOS prompt disguise
  if(page == interface_page::briefing && tower.lines().empty()) {
    page = interface_page::flight;
    return;
  }
  session_running = true;
  boss_return = page == interface_page::briefing ? interface_page::briefing : interface_page::flight;
  page = interface_page::boss;
}
void front_end::leave_boss() {
  page = boss_return;
  fit_text();
}
void front_end::show_current_score(sortie_statistics const &result, std::string_view const practised) {
  /// F3 inspects this sortie without finalizing or saving it
  practice = practised;
  latest_result = result;
  session_running = true;
  page = interface_page::current_score;
}
std::optional<world::mission_start> front_end::take_relocation() {
  /// Consume a mission selection without recreating the theatre or losing already destroyed objectives
  return std::exchange(pending_relocation, std::nullopt);
}
void front_end::character(uint32_t const codepoint) {
  if(pending_launch) return;
  ++acted;
  if(grouped_options()) {
    auto const tab{codepoint < 128 ? option_tabs.find(static_cast<char>(std::tolower(static_cast<int>(codepoint)))) : std::string_view::npos};
    if(tab != std::string_view::npos) choose_options(static_cast<option_group>(tab));
    return;
  }
  if(shows_control_tabs()) {
    auto const tab{codepoint < 128 ? control_tabs.find(static_cast<char>(std::tolower(static_cast<int>(codepoint)))) : std::string_view::npos};
    if(tab != std::string_view::npos) choose_controls(static_cast<touch_controls>(tab));
    return;
  }
  if(page == interface_page::control_setup || page == interface_page::bindings) return;
  if(page == interface_page::menu && !session_running && !at_home() && (codepoint == 'r' || codepoint == 'R')) {
    read_registration();
    return;
  }
  if(page == interface_page::new_theatre && fills_screen(page)) {
    // Its tabs, as the missions' without training.
    if(auto const tab{codepoint < 128 ? mission_tabs.find(static_cast<char>(std::tolower(static_cast<int>(codepoint)))) : std::string_view::npos}; tab != std::string_view::npos && tab != 0) {
      attempt([&]{
        choose_group(static_cast<world::theatre_group>(tab - 1));
        selection = 0;
      });
      return;
    }
  }
  if(page == interface_page::new_theatre && (codepoint == 'b' || codepoint == 'B')) {
    attempt([this]{
      open_chosen_world();                                                     // Building in a theatre opens it, as accepting it would.
      pending_launch = launch_request{
        .theatre{std::string{world::theatres(group)[selection].name}},
        .invincible{true},
        .comments{false},
        .editing{true},
      };
    });
    return;
  }
  /// Text prompts own characters; elsewhere the yellow original shortcut executes its menu entry immediately
  if(page == interface_page::briefing) {
    if(tower.lines().empty()) {
      page = interface_page::flight;
      return;
    }
    switch(codepoint) {
    case 6:
    case 14:
    case 'j':
    case '2':
    case '6':
      command(interface_command::down);
      break;
    case 2:
    case 16:
    case 'k':
    case '4':
    case '8':
      command(interface_command::up);
      break;
    case 25:
    case ' ':
      command(interface_command::page_down);
      break;
    case 'd':
      move_briefing(scrolls_text() ? lay_out_text().rows / 2 : tower_briefing::half_page);
      break;
    case 'u':
      move_briefing(-(scrolls_text() ? lay_out_text().rows / 2 : tower_briefing::half_page));
      break;
    case 20:
    case 'g':
      command(interface_command::home);
      break;
    case 18:
    case 'G':
      command(interface_command::end);
      break;
    case 15:
      command(interface_command::page_up);
      break;
    case 8:
    case 27:
    case 'q':
      command(interface_command::cancel);
      break;
    case 10:
    case 13:
      command(interface_command::accept);
      break;
    default:
      break;
    }
    return;
  }
  if(page == interface_page::pilot_name) {
    if(codepoint >= 32 && codepoint < 127 && entered_name.size() < 20) entered_name += static_cast<char>(codepoint);
    return;
  }
  if(codepoint == 32 && (page == interface_page::high_scores || page == interface_page::notice || page == interface_page::help || page == interface_page::story || page == interface_page::title)) return;
  if(page == interface_page::training_value || (page == interface_page::documentation && document_chapter == 0)) {
    if(codepoint < '0' || codepoint > '9') return;
    if(shows_list()) {
      // The chapter of that number, or of the two typed one after the other if there is one.
      numeric_input += static_cast<char>(codepoint);
      if(numeric_input.size() > 2 || static_cast<unsigned int>(std::stoi(numeric_input)) > choice_count()) numeric_input = static_cast<char>(codepoint);
      if(auto const chapter{static_cast<unsigned int>(std::stoi(numeric_input))}; chapter != 0) selection = chapter - 1;
      settle_list();
    } else if(numeric_input.size() < 2) {
      numeric_input += static_cast<char>(codepoint);
    }
    return;
  }
  if(page == interface_page::unavailable_pilot || page == interface_page::resurrect_activate) {
    bool const resurrecting{page == interface_page::unavailable_pilot};
    if((codepoint == 'y' || codepoint == 'Y') && (!resurrecting || campaign.pilots()[pilot_index].unavailable())) {
      attempt([&]{
        if(resurrecting) campaign.resurrect(pilot_index);
        campaign.activate(pilot_index);
        bool const again{std::exchange(again_once_alive, false)};
        navigate(again ? interface_page::menu : interface_page::roster);       // First, so that a saved world that can't be read is told of there.
        sync_pilot();
        if(again) fly_again();
      });
      return;
    } else if(!resurrecting) {
      leave_inactive();
      return;
    }
    if(again_once_alive) {
      attempt([this]{leave_pilot();});
      return;
    }
    navigate(interface_page::roster);
    return;
  }
  if(page == interface_page::completed_theatre) {
    if(codepoint == 'y' || codepoint == 'Y') {
      accept();
    } else {
      navigate(interface_page::theatres);
    }
    return;
  }
  if(may_fly_again() && (codepoint == 'f' || codepoint == 'F')) {
    attempt([this]{fly_again();});
    return;
  }
  if(page == interface_page::missions || page == interface_page::mission) {
    char const letter{codepoint < 128 ? static_cast<char>(std::tolower(static_cast<int>(codepoint))) : '\0'};
    if(auto const tab{mission_tabs.find(letter)}; tab != std::string_view::npos) {
      attempt([&]{choose_tab(static_cast<unsigned int>(tab));});
    } else if(letter == 'f' || letter == 'm' || (letter == 'a' && !training_tab)) {
      attempt([&]{press_mission_button(letter);});
    }
    return;
  }
  if(page == interface_page::campaign_victory || page == interface_page::post_mission_report || page == interface_page::no_objectives || page == interface_page::career_announcement) {
    accept();
    return;
  }
  if(page == interface_page::no_aircraft) {
    auto const active{campaign.active_theatre()};
    if((codepoint == 'p' || codepoint == 'P') && active && saved_theatres[*active].stored_aircraft != 0) {
      prepared_launch->reserve_aircraft = true;
      accept();
    } else {
      navigate(interface_page::starting_airfield);
    }
    return;
  }
  if(page == interface_page::starting_airfield && (codepoint == 'i' || codepoint == 'I')) {
    document_lines = prepared_world ? resources::airfield_survey(*prepared_world, world::multiple_airfields(*prepared_world) ? selection : starting_airfield) : std::vector<std::string>{};
    scroll = 0;
    document_name = world::airfield_names[prepared_world && world::multiple_airfields(*prepared_world) ? selection : world::central_airfield];
    navigate(interface_page::airfield_information);
    return;
  }
  if(page == interface_page::pilot_delete || page == interface_page::pilot_resurrect || page == interface_page::score_delete_confirmation) {
    command(interface_command::cancel);
    return;
  }
  if(page == interface_page::pilot_activate) {
    if(codepoint == 'y' || codepoint == 'Y' || codepoint == 'n' || codepoint == 'N') {
      selection = codepoint == 'n' || codepoint == 'N' ? 1 : 0;
      accept();
    }
    return;
  }
  if(page == interface_page::high_scores || page == interface_page::notice || page == interface_page::current_score || page == interface_page::sortie_summary) {
    accept();
    return;
  }
  std::string_view shortcuts;
  switch(page) {
  case interface_page::menu:
    if(paused()) shortcuts = "roce";
    if(!session_running) shortcuts = at_home() ? "fmpor" : two_player_pad ? "dcthsomvpixw" : "dcthsomvpix";
    break;
  case interface_page::more:
    shortcuts = two_player_pad ? "scdbtrmpuhixw" : "scdbtrmpuhix";
    break;
  case interface_page::leaving:
    shortcuts = codepoint == 'y' || codepoint == 'Y' || codepoint == 'n' || codepoint == 'N' ? "yn" : "xs";
    break;
  case interface_page::quit_confirmation:
    if(fills_screen()) shortcuts = "ek";
    break;
  case interface_page::campaigns:
    shortcuts = "eopdbihtr";
    break;
  case interface_page::demonstrations:
    shortcuts = "123r";
    break;
  case interface_page::roster:
    shortcuts = "cadlenvir";
    break;
  case interface_page::theatres:
    shortcuts = "foadvpmcir";
    break;
  case interface_page::training:
    shortcuts = "fwndpir";
    break;
  case interface_page::training_counts:
  case interface_page::training_wickedness:
    shortcuts = "mgar";
    break;
  case interface_page::control_setup:
  case interface_page::bindings:
    break;
  case interface_page::high_score_menu:
    shortcuts = "scfdir";
    break;
  case interface_page::score_delete:
    shortcuts = "scfir";
    break;
  case interface_page::story:
  case interface_page::title:
    accept();
    return;
  default:
    break;
  }
  if(codepoint >= 128) return;
  auto const index{shortcuts.find(static_cast<char>(std::tolower(static_cast<unsigned char>(codepoint))))};
  if(index != std::string_view::npos) {
    selection = static_cast<unsigned int>(index);
    accept();
  }
}
bool front_end::editing_name() const noexcept {
  /// Space and Backspace belong to the active text prompt, rather than triggering menu navigation
  return page == interface_page::pilot_name || page == interface_page::training_value;
}
bool front_end::asking_number() const noexcept {
  /// The pages whose prompt takes digits, which a keyboard on screen must offer
  return page == interface_page::training_value || (page == interface_page::documentation && document_chapter == 0 && !fills_screen(page));
}
bool front_end::take_finish() {
  /// Consume one confirmed end request; the application records and presents the actual result
  return std::exchange(pending_finish, false);
}
void front_end::finish_sortie(sortie_statistics const &result, pilot_record const *const previous, pilot_record const *const previous_theatre) {
  /// Match native result priority before showing the sortie statistics in the same executable
  latest_result = result;
  auto const *current{campaign.active_pilot()};
  pending_campaign_victory = campaign.current_campaign() == world::campaign_id::other_worlds && previous && current
    && previous->rank() != pilot_rank::general && current->rank() == pilot_rank::general && !result.has(sortie_status::killed);
  mission_prior = previous_theatre ? *previous_theatre : previous ? *previous : pilot_record{};
  returned_pilot = campaign.active_pilot() ? std::optional{*campaign.active_pilot()} : std::nullopt;
  mission_report_title = "MISSION REPORT";
  if(previous_theatre) {
    auto const active{campaign.active_theatre()};
    auto const worlds{campaign.theatres()};
    if(active && *active < worlds.size()) mission_report_title += ":  " + worlds[*active].title + " Theater of Operations";
  }
  announcements.clear();
  if(previous) {
    if(auto const *pilot{campaign.active_pilot()}) {
      bool const posthumous{result.has(sortie_status::killed)};
      std::string const salutation{pilot->resurrections() != 0 ? std::format(" ({} res.),", pilot->resurrections()) : posthumous ? "," : "!"};
      auto const greeting{std::string{posthumous ? "" : "Congratulations "} + std::string{rank_abbreviation(pilot->rank())} + " " + pilot->name() + salutation};
      unsigned int const promotions{static_cast<unsigned int>(std::to_underlying(pilot->rank()) - std::to_underlying(previous->rank()))};
      std::array<std::string_view, 4> constexpr praise{"", "dazzling ", "fantastic ", "really-beyond-belief "};
      if(promotions != 0) {
        announcements.push_back({
          .lines{(posthumous ? "Former " : "Congratulations former ") + std::string{rank_abbreviation(previous->rank())} + " " + pilot->name() + salutation,
            std::string{posthumous ? "For a " : "For your "} + std::string{praise[std::min(promotions - 1, 3u)]} + "display of combat",
            posthumous ? "prowess, is posthumously promoted to the rank of" : "prowess, you have been promoted to the rank of"},
          .promotion{pilot->rank()},
        });
      }
      std::array<medal, 10> constexpr presentation_order{medal::service_award, medal::purple_heart, medal::bronze_star, medal::silver_star, medal::gold_star,
        medal::stellar_cluster, medal::distinguished_service_cross, medal::theatre_combat, medal::distinguished_flying_cross, medal::combat_master};
      std::array<std::string_view, 10> constexpr citations{
        "surviving extreme injury in combat", "inflicting heavy damage to the enemy", "inflicting severe damage to the enemy",
        "inflicting extreme damage to the enemy", "extraordinary accomplishment of objectives", "surviving numerous combat sorties",
        "inflicting catastrophic damage to the enemy", "Completely obliterating the Alien threat",
        "extraordinary services without losing a plane", "completing all mission objectives within a T-of-O",
      };
      for(auto const kind : presentation_order) {
        if(pilot->awards(kind) != previous->awards(kind)) {
          announcements.push_back({
            .lines{greeting, "For " + std::string{citations[std::to_underlying(kind) - std::to_underlying(medal::purple_heart)]} + (posthumous ? "," : ""),
              std::string{posthumous ? "is posthumously " : "you have been "} + (kind == medal::combat_master ? "designated a" : "awarded the")},
            .decoration{kind},
          });
        }
      }
    }
  }
  session_running = false;
  unsigned int panel{9};
  if(result.has(sortie_status::earth_saved)) {
    panel = 14;
  } else if(result.has(sortie_status::killed)) {
    panel = result.has(sortie_status::ejected) ? 7 : 4;
    if(result.has(sortie_status::ejected)) {
      switch(static_cast<world::object_type>(result.contacting_type)) {
      case world::object_type::aa_shell:
      case world::object_type::shell:
        panel = 10;
        break;
      case world::object_type::kla:
        panel = 11;
        break;
      case world::object_type::crater:
        panel = 12;
        break;
      case world::object_type::bee_swarm:
      case world::object_type::barrage_balloon:
        panel = 13;
        break;
      default:
        break;
      }
    }
  } else if(result.has(sortie_status::captured)) {
    panel = 8;
  } else if(result.has(sortie_status::home) && result.friendly_destroyed != 0) {
    panel = 6;
  } else if(result.has(sortie_status::rescued)) {
    panel = 1;
  } else if(result.has(sortie_status::crashed_away)) {
    panel = 2;
  } else if(result.has(sortie_status::crashed_home)) {
    panel = 3;
  } else if(result.has(sortie_status::home)) panel = result.has(sortie_status::landed) ? 0 : 5;
  show_outcome(panel);
}
std::optional<launch_request> front_end::take_launch() {
  /// Consume launch requests once so the main loop can replace its owned session safely
  if(pending_launch) flown = pending_launch;
  return std::exchange(pending_launch, std::nullopt);
}
bool front_end::in_flight() const noexcept {
  /// Simulation and flight controls run only while the flight page owns input
  return page == interface_page::flight;
}
std::string_view front_end::page_words() const noexcept {
  return said;
}
std::string_view front_end::screen_title() const noexcept {
  return shown_name;
}
bool front_end::goes_back() const noexcept {
  return page != interface_page::menu || session_running || !on_phone();
}
bool front_end::shows_picture() const noexcept {
  return page == interface_page::outcome || page == interface_page::radio || skips();
}
bool front_end::skips() const noexcept {
  return page == interface_page::story || page == interface_page::title || page == interface_page::ending;
}
bool front_end::quitting() const noexcept {
  /// Keep window-system shutdown outside the core menu state machine
  return quit_requested;
}
interface_page front_end::current_page() const noexcept {
  /// Expose page state for scripted UI traversal without coupling to GLFW
  return page;
}

} // namespace corncob::game
