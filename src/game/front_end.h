#pragma once

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include "audio/music_cue.h"
#include "game/campaign.h"
#include "game/preferences.h"
#include "game/session.h"
#include "game/tower_briefing.h"
#include "graphics/interface.h"
#include "graphics/menu_canvas.h"
#include "graphics/page_canvas.h"
#include "graphics/space_sequence.h"
#include "graphics/title_sequence.h"
#include "resources/cockpit_mask.h"
#include "resources/radio_messages.h"
#include "world/training.h"
#include "world/world.h"

namespace corncob::game {

enum class interface_command {
  any_key,
  up,
  down,
  previous,
  next,
  accept,
  cancel,
  help,
  page_up,
  page_down,
  backspace,
  details,
  home,
  end,
};
enum class interface_page {
  title,
  ending,
  story,
  menu,
  campaigns,
  demonstrations,
  campaign_victory,
  theatres,
  missions,
  mission,
  more,
  leaving,
  new_theatre,
  open_theatre,
  theatre_records,
  theatre_delete,
  training,
  training_counts,
  training_wickedness,
  training_value,
  control_setup,
  bindings,
  mission_briefing,
  starting_airfield,
  no_aircraft,
  no_objectives,
  completed_theatre,
  unavailable_pilot,
  resurrect_activate,
  career_announcement,
  post_mission_report,
  airfield_information,
  roster,
  pilots,
  pilot_name,
  pilot_delete,
  records,
  medals,
  sortie_summary,
  high_scores,
  high_score_menu,
  score_delete,
  score_delete_confirmation,
  menu_information,
  documentation,
  registration,
  notice,
  pilot_activate,
  pilot_resurrect,
  current_score,
  boss,
  radio,
  briefing,
  help,
  quit_confirmation,
  outcome,
  flight,
};
struct launch_request {
  std::string theatre;
  std::optional<world::training_setup> training{};
  bool invincible{false};
  bool comments{true};
  bool reserve_aircraft{false};
  unsigned int airfield{4};
  bool editing{false};
  std::string recording{};
  bool two_players{false};                                                     // On one screen, outside any pilot's career.
};

// A step of a choice's value, down or up.
struct menu_step {
  unsigned int choice;
  int by;

  bool operator==(menu_step const &) const = default;
};

// Something to tap on a menu's page, in the page's pixels, and what it does: takes a choice by its number, steps
// one's value, gives a command, or types a letter.
struct menu_spot {
  enum class tapped {
    acts,
    shows_first,                                                               // Shows the choice beside the list, and takes it once shown.
    shows,
    acts_if_brief,                                                             // Not for a finger that rested on it.
  };
  int left;
  int top;
  int right;
  int bottom;
  std::variant<unsigned int, interface_command, char, menu_step> act;
  tapped answer{tapped::acts};
};

// What the session's record calls it: a choice's number, with + or - for a step of its value, or a key's name.
std::string name_of(menu_spot const &spot);

// What a touch device has on its screen to fly and walk with, in the words of the app that draws it: its pages name no keys.
struct touch_words {
  enum class shape {
    button,
    round,
    slider_up,
    slider_across,
    tilt,
  };
  struct control {
    shape drawn;
    std::string name;                                                          // As its button has it.
    std::string does;
  };
  std::vector<control> flying;
  std::vector<control> walking;
  std::map<resources::radio_notice, std::vector<std::string>> radio;           // What the radio says where the original names keys.
};

// The groups the options stand in.
enum class option_group {
  controls,
  graphics,
  sound,
  game,
};

struct control_setup {
  int joystick_device{-1};
  bool beginner_flight{true};
};

class front_end {
public:
  static render::video_size constexpr menu_size{640, 400};                     // In which places on the original menus are given.

private:
  resources::collection const &assets;
  resources::collection expansion_assets;
  world::theatre_group group{world::theatre_group::earth};
  unsigned int starting_airfield{4};
  campaign_store &campaign;
  std::array<uint8_t, 4096> menu_font;
  enum class roster_action {
    activate,
    records,
    rename,
    resurrect,
    remove
  };
  roster_action pilot_action{roster_action::activate};
  unsigned int pilot_index{0};
  bool end_ready{true};                                                        // As let_end has it.
  unsigned int asked_world{0};                                                 // The saved one that the question before deleting it is about.
  unsigned int score_list{0};
  std::optional<graphics::space_sequence> ending;
  std::optional<graphics::title_sequence> title;
  render::framebuffer radio_backdrop;
  std::optional<resources::radio_message> radio;
  bool map_after_radio{false};
  bool pending_map{false};
  bool pending_abort{false};
  std::string entered_name;
  std::string feedback;
  bool renaming{false};
  bool pending_finish{false};
  bool pending_campaign_victory{false};
  std::string practice;                                                        // What the score so far is of, if no mission.
  pilot_record mission_prior;
  std::optional<pilot_record> returned_pilot;
  std::string mission_report_title;
  world::training_setup training;
  control_setup controls;
  preferences settings;
  std::string renderer_problem;
  bool joystick_found{true};
  std::optional<bool> two_player_pad;                                          // Where two players are offered, whether a controller is connected.
  bool binding_capture{false};
  touch_words touch;
  enum class touch_controls {
    flying,
    walking,
    keys,
  };
  static std::string_view constexpr control_tabs{"fwk"};
  static std::string_view constexpr reserved_keys{"F1-F4 are reserved for boss, intelligence, score and control help."};
  touch_controls controls_tab{touch_controls::flying};
  touch_controls touch_tab{touch_controls::flying};                            // The last of them but the keys.
  bool on_foot{false};
  bool keyboard_found{false};                                                  // Asked of a touch device alone.
  void adjust_setting(int direction);
  void choose_beside(int by);
  void toggle_music();
  void save_settings();
  tower_briefing tower;
  interface_page boss_return{interface_page::flight};
  void leave_boss();
  std::optional<world::mission_start> pending_relocation;
  struct mission_box {
    unsigned int line;                                                         // Where it begins, and how many it is high.
    unsigned int lines;
    world::mission_start to;
  };
  struct text_line {
    std::string words;
    bool marked{false};
    bool narrow{false};                                                        // In small letters on a page of large ones, as a table too wide for those is.
  };
  std::vector<text_line> page_text;                                            // What a page to read has to say, as wide as it is: the tower's words,
  std::vector<mission_box> mission_starts;                                     // and the boxes among them: an errand's, and the others' for whoever is in an aircraft.
  bool may_start{true};
  std::optional<sortie_statistics> latest_result;
  struct career_announcement {
    std::vector<std::string> lines;
    std::optional<medal> decoration{};
    std::optional<pilot_rank> promotion{};
  };
  std::vector<career_announcement> announcements;
  unsigned int announcement_index{0};
  std::vector<resources::presentation_panel> stories;
  std::vector<resources::presentation_panel> outcomes;
  std::vector<resources::cockpit_mask> help_screens;
  interface_page page{interface_page::title};
  interface_page return_page{interface_page::menu};
  unsigned int selection{0};
  std::map<interface_page, unsigned int> remembered_selection;
  unsigned int training_field{0};
  interface_page training_editor{interface_page::training_counts};
  interface_page information_return{interface_page::menu};
  unsigned int information_section{1};
  std::optional<unsigned int> list_top;                                        // Where a drag or a tap left the page's list, or none.
  mutable graphics::menu_canvas::lettering letters;                            // The words of an original page as last drawn.
  mutable std::vector<menu_spot> spots;                                        // What the latest frame drew to tap,
  unsigned int acted{0};                                                       // which goes for nothing once anything has acted since:
  mutable std::optional<unsigned int> drawn;                                   // how often it had by that frame.
  mutable interface_page drawn_page{interface_page::title};                    // The page it showed, which not only those change.
  mutable std::string said;                                                    // What a page that isn't the original's last said.
  mutable std::string shown_name;                                              // The heading or title the latest menu frame drew.
  unsigned int document_chapter{0};
  std::string document_name;                                                   // What is read in place of a chapter.
  bool wants_typing{false};                                                    // A name is to be typed, for which a device may have to show its keys.
  std::string numeric_input;
  // The mission picker: its worlds, whether its training tab shows instead, and where the pages it shares go back to.
  struct mission_choice {
    enum class progress {
      untouched,
      begun,
      finished,
    };
    world::theatre_definition const *world;
    progress state{progress::untouched};
    std::optional<unsigned int> saved{};                                       // The one of the pilot's open theatres it flies in,
    unsigned int copies{0};                                                    // of so many.
  };
  std::vector<mission_choice> mission_choices;
  static std::string_view constexpr mission_tabs{"teop"};                      // Each tab's letter, as they stand: training, then the groups.
  bool training_tab{false};
  static std::string_view constexpr option_tabs{"cgsa"};
  unsigned int more_rows() const noexcept;                                     // How many of More's stand in a column.
  static unsigned int constexpr more_choices{12};                              // Without two players, after them where they are offered.
  option_group options_group{option_group::graphics};
  graphics::menu_screen page_screen;                                           // Which the pages that aren't the original's fill.
  interface_page notice_before{interface_page::menu};                          // Where a notice returns to,
  interface_page menu_before{interface_page::menu};                            // which of the pages that lead to the others did last,
  interface_page demonstrations_before{interface_page::campaigns};             // which led to the demonstrations,
  interface_page title_before{interface_page::menu};                           // to the title animation,
  interface_page flight_before{interface_page::menu};                          // to a flight,
  interface_page launch_before{interface_page::theatres};                      // and where a launch given up does.
  bool straight{false};                                                        // The airfield is settled, and isn't asked for.
  bool offers_again{false};                                                    // The sortie now ending was launched here.
  bool again_once_alive{false};                                                // Resurrecting the pilot flies again.
  bool detailed_records{false};
  bool combat_invulnerable{false};
  bool comments_enabled{true};
  bool automatic_centering{true};
  bool force_centering{false};
  std::vector<std::string> document_lines;
  unsigned int story_index{0};
  double story_intensity{0.0};
  bool advancing_story{false};
  unsigned int help_index{0};
  unsigned int notices{0};                                                     // Told of so far.
  unsigned int scroll{0};
  unsigned int outcome_index{0};
  std::string selected_theatre;
  std::optional<launch_request> pending_launch;
  std::optional<launch_request> flown;                                         // The flight begun last, if the menus launched it.
  std::string flight_aim;                                                      // What a paused one is for, if known,
  std::string ending_score;                                                    // and what ending it there does to its score.
  std::optional<launch_request> prepared_launch;
  std::optional<world::theatre> prepared_world;
  std::vector<saved_theatre> saved_theatres;
  bool quit_requested{false};
  bool session_running{false};
  unsigned int radio_messages{0};                                              // Shown so far.
  bool music_on{true};

  resources::collection const &campaign_assets() const noexcept;
  void choose_group(world::theatre_group selected, bool remember = true);
  void remember_group(world::theatre_group chosen);
  // Changes a setting now and on disk, and no other there.
  void remember(std::function<void(preferences &)> const &change);
  void accept();
  void navigate(interface_page destination);
  unsigned int first_choice(interface_page of) const noexcept;
  void sync_pilot();
  void information(unsigned int section);
  std::string_view document_text(std::string_view name) const;
  void document(std::string_view text, unsigned int section);
  void notice(std::string message);
  // Does it, or says why it can't be done.
  void attempt(std::function<void()> const &act);
  void launch_combat();
  void choose_airfield();
  void open_chosen_world();
  void launch();
  void launch_two_players();
  launch_request training_launch() const;
  bool ready_to_fly();
  void finish_reports();
  void return_home();
  bool reporting() const noexcept;
  bool may_fly_again() const noexcept;                                         // From a report.
  // The last mission flown, or the active theatre; none before either.
  std::optional<flown_mission> mission_to_repeat() const;
  void fly_again();
  // Whether to resurrect a pilot, before flying again, and what follows if not.
  void ask_about(unsigned int pilot);
  void leave_pilot();
  void stand_down();
  void leave_inactive();
  // Takes a world as the menus do by hand, opening or activating it: at once, from an airfield given or else the one
  // its flights start at, or asking which.
  void fly_mission(std::string_view theatre, bool at_once, std::optional<unsigned int> airfield = std::nullopt);
  void fly_straight();
  void open_missions();
  void list_missions();
  unsigned int shown_tab() const noexcept;
  void choose_tab(unsigned int tab);
  void focus(interface_page part);
  void press_mission_button(char button);
  unsigned int chosen_mission() const;
  // Where a page's tabs and its list of so many rows stand, each row a box and the gap under it.
  struct page_list {
    int tabs;
    int tabs_foot;
    int top;
    int pitch;
    int rows;
    int foot;
  };
  page_list lay_out_list() const noexcept;
  int page_foot() const noexcept;
  graphics::menu_screen page_area() const noexcept;                            // What of the screen the page has for what it says.
  bool shows_back() const noexcept;
  int heading_height() const noexcept;
  // What the pages that fill the screen share.
  void spot(graphics::page_canvas::box const &area, decltype(menu_spot::act) act, menu_spot::tapped answer = menu_spot::tapped::acts) const;
  void draw_heading(graphics::page_canvas &canvas, int middle, std::string_view heading, std::string_view aside) const;
  void draw_choice(graphics::page_canvas &canvas, graphics::page_canvas::box const &area, unsigned int index, std::string_view name, std::string_view about, bool first = false, menu_spot::tapped answer = menu_spot::tapped::acts) const;
  void draw_frame(graphics::page_canvas &canvas, int foot) const;
  std::array<graphics::page_canvas::box, 5> lay_out_boxes(int top, int foot, int apart) const noexcept;
  void draw_tabs(graphics::page_canvas &canvas, page_list const &places, std::span<std::string_view const> names, std::string_view letters, unsigned int chosen) const;
  void draw_scrolling(graphics::page_canvas &canvas, int x, page_list const &places, unsigned int first, unsigned int end, unsigned int length) const;
  void draw_keys(graphics::page_canvas &canvas, std::string_view keys, std::string_view escape) const;
  // A flight's pages: its controls, the tower's briefing and its reports.
  bool roomy() const noexcept;                                                 // A screen of touch large enough for large letters on every line.
  bool shows_keys() const noexcept;                                            // The controls' page is that of the keys.
  void choose_touch_tab() noexcept;
  void choose_controls(touch_controls tab);
  bool shows_control_tabs() const noexcept;
  void step_controls(int by);
  page_list lay_out_keys() const noexcept;
  void render_controls(render::framebuffer &target) const;
  void draw_touch_controls(graphics::page_canvas &canvas) const;
  // Texts that a finger, the wheel or the arrows scroll by lines.
  bool reads_document() const noexcept;
  void write_text();
  void fit_text();
  void write_document();
  void render_text(render::framebuffer &target) const;
  bool scrolls_text() const noexcept;
  bool large_text() const;                                                     // Whether the page's text has the larger letters.
  page_list lay_out_text() const;
  unsigned int text_length() const;
  unsigned int first_line() const;
  void scroll_text(int lines);
  void move_briefing(int lines);
  void say_on_touch(resources::radio_notice notice);
  void write_briefing();
  void choose_start();
  void render_briefing(render::framebuffer &target) const;
  int draw_going_on(graphics::page_canvas &canvas, std::string_view words) const;
  int report_top() const noexcept;                                             // Where a report's score begins, under its first line.
  void draw_counts(graphics::page_canvas &canvas, sortie_statistics const &result, pilot_record const &after, pilot_record const *before, std::string_view first, int from, int foot) const;
  int draw_standing(graphics::page_canvas &canvas, std::string_view status, pilot_record const &record) const;
  void draw_career(graphics::page_canvas &canvas, pilot_record const *pilot, std::string_view first, int foot) const;
  void draw_report(graphics::page_canvas &canvas, sortie_statistics const &result, pilot_record const &after, pilot_record const &before, score_context context, int from, int foot) const;
  void render_current_score(render::framebuffer &target) const;
  void render_sortie_report(render::framebuffer &target) const;
  void render_career_report(render::framebuffer &target) const;
  void render_announcement(render::framebuffer &target) const;
  void render_victory(render::framebuffer &target) const;
  // The pages between flights: choices, each with a line on what it does; lists, with what is told of the one chosen beside
  // them; questions; and the few with a shape of their own.
  struct page_choice {
    unsigned int index;                                                        // Its place among the original's.
    std::string name;
    std::string about;
  };
  struct page_button {
    std::string words;
    decltype(menu_spot::act) act;
    std::string_view key{};                                                    // Which does the same.
    bool entered{false};                                                       // It is what Enter does.
    bool ends{false};                                                          // It ends or deletes something, and stands small and in the middle.
  };
  struct page_question {
    std::string heading;
    std::vector<std::string> lines;
    std::vector<page_button> buttons;
  };
  struct page_detail {
    std::string title;
    std::vector<std::string> facts;
    std::vector<std::string> about;
    std::vector<page_button> buttons;                                          // The first leads.
  };
  struct page_row {
    std::string name;
    std::string_view mark;                                                     // How far the pilot has come there, or who isn't fit.
    render::rgba_pixel colour;
  };
  std::vector<page_choice> page_choices() const;
  void step_choices(int by, bool round);
  std::optional<page_question> page_asks() const;
  bool deletes_unasked() const;
  bool ends_for_good(decltype(menu_spot::act) const &act) const;
  bool shows_list() const noexcept;
  bool shows_steps() const noexcept;                                           // How many enemies training has, or how strong.
  world::training_defence &chosen_defence() noexcept;
  void step_training(int by);
  std::string defences(bool strengths) const;
  std::vector<std::string> chapters() const;
  std::vector<page_row> list_rows() const;
  page_detail detail_of_list(size_t columns, int room) const;
  std::string page_heading() const;
  void draw_button(graphics::page_canvas &canvas, graphics::page_canvas::box const &area, page_button const &button) const;
  void draw_steps(graphics::page_canvas &canvas, graphics::page_canvas::box const &area, unsigned int index, std::string_view name, std::string_view about, std::string_view value, std::string_view note) const;
  void render_between(render::framebuffer &target) const;
  void draw_choices(graphics::page_canvas &canvas, std::span<page_choice const> choices) const;
  void draw_question(graphics::page_canvas &canvas, page_question const &asked) const;
  void draw_detail(graphics::page_canvas &canvas, graphics::page_canvas::box const &panel) const;
  void draw_training(graphics::page_canvas &canvas) const;
  void draw_naming(graphics::page_canvas &canvas) const;
  void draw_records(graphics::page_canvas &canvas) const;
  void draw_scores(graphics::page_canvas &canvas) const;
  std::string pilot_in_short() const;
  std::string mission_name(std::string_view theatre, std::optional<unsigned int> airfield) const;
  void render_list(render::framebuffer &target) const;
  // The main menu and the options, unless they are the original's, and the pages with all the rest and before leaving.
  bool at_home() const noexcept;
  bool paused() const noexcept;                                                // In a flight's menu, unless it is the original's.
  bool fills_screen(interface_page which) const noexcept;
  void step_home(int by);
  // On a phone's screen, where nothing but Exit, once answered, closes the app.
  bool on_phone() const noexcept;
  void leave_game();
  bool grouped_options() const noexcept;
  void render_home(render::framebuffer &target) const;
  void render_paused(render::framebuffer &target) const;
  void render_ending_sortie(render::framebuffer &target) const;
  std::string flight_name() const;
  bool unscored() const noexcept;
  void render_more(render::framebuffer &target) const;
  void render_leaving(render::framebuffer &target) const;
  void render_notice(render::framebuffer &target) const;
  std::vector<std::string> notice_lines(size_t columns) const;
  void render_options(render::framebuffer &target) const;
  void choose_more();
  void build_world();
  void play_title();
  void read_registration();
  void read_manual();
  void read_text(std::string_view name);
  void save_manuals();
  // An option goes by its row in the original menus' list, however it is shown.
  std::vector<unsigned int> options_in(option_group group) const;
  unsigned int chosen_option() const;
  void choose_options(option_group group);
  void step_options(int by);
  void switch_menus();
  std::string option_value(unsigned int option) const;
  std::string option_note(unsigned int option, std::string_view about) const;
  void render_menus(render::framebuffer &target) const;
  unsigned int choice_count() const;
  // How many of the page's choices show at once, where the list may be longer, how long the list is, and the first that
  // shows.
  unsigned int visible_choices() const;
  unsigned int list_length() const;
  unsigned int first_shown() const;
  void settle_list();
  bool on_words(double x, double y) const;
  bool shown_as_drawn() const noexcept;
  bool any_key_continues() const;
  // Rows of choices to tap, count of them from first on, from a cell to the column at right.
  void spot_rows(int column, int row, int right, unsigned int count, unsigned int first = 0, menu_spot::tapped answer = menu_spot::tapped::acts) const;
  // The words of a line drawn from a cell, to tap.
  void spot_words(int column, int row, std::string_view line, std::string_view words, decltype(menu_spot::act) act) const;
  void draw_menu(graphics::interface_canvas &canvas, graphics::menu_canvas &screen, std::string_view title, std::span<std::string_view const> choices) const;

public:
  front_end(resources::collection const &assets, campaign_store &campaign, bool skip_intro = false, bool start_in_flight = false, std::optional<control_setup> controls = std::nullopt, std::optional<bool> music_enabled = std::nullopt);
  preferences &options() noexcept;
  // Why the GPU renderer is not drawing although chosen, for Options; empty while it draws or is not chosen.
  void set_renderer_problem(std::string reason);
  // Whether the chosen joystick is connected, so the menus name the input actually in use.
  void set_joystick_found(bool found) noexcept;
  // What a touch device's own controls are called and do, and whether it has a keyboard too, for the pages about them.
  void tell_touch(touch_words words);
  void set_keyboard_found(bool found) noexcept;
  // Whether the flight's player is on foot, whose controls a touch device then shows first.
  void set_walking(bool walking) noexcept;
  // Adds the game for two players on one screen to the main menu. It needs a controller, of which one may be connected.
  void offer_two_players(bool controller_connected) noexcept;
  void set_fullscreen(bool enabled);
  bool capturing_binding() const noexcept;
  bool bind_input(int key, int mouse = -1);
  void wheel(int steps);
  // Draws the pages that aren't the original's to fill this screen, for fingers if it has a thumb's height: larger letters,
  // taller rows and no hints about keys.
  void use_screen(graphics::menu_screen const &filled);
  // Whether the page fills its screen, and in what places on it are given, whatever size it is drawn at.
  bool fills_screen() const noexcept;
  render::video_size page_size() const noexcept;
  // How far a drag goes for each row of the page's list.
  double drag_row() const;
  // Moves a text, or a list longer than shows at once, by rows, as a drag does: positive towards its end.
  // Returns how many it moved, either way.
  int drag(int rows);
  // Taps or clicks a place of the page as last drawn, in its places. What it took, for the session's record: a choice's
  // number, a key's name, or "any" where any key goes on; none where there is nothing to tap, or something that ends the
  // sortie, or can't be undone, was held for longer than a tap that is meant.
  static double constexpr longest_tap{1.0};
  // One that may not end yet does nothing on an answer that can't be undone.
  std::optional<std::string> tap(double x, double y, double held = 0, bool may_end = true);
  // What the page last drawn has to tap.
  std::span<menu_spot const> tappable() const noexcept;
  // Which of the pages that follow one another under one name shows: the story's pictures, the career's announcements, the
  // guide's chapters, the help's screens, the radio's messages, the list of worlds or the report over it, and a notice over
  // another.
  unsigned int current_part() const noexcept;
  // Whether what a tap can't undo, on a page that asks about it, may be answered yet: until then its box is dimmed.
  void let_end(bool ready) noexcept;
  // How often a key, a tap, a drag or the wheel has acted on the pages.
  unsigned int acts() const noexcept;
  control_setup const &flight_controls() const noexcept;
  // A flight model chosen for this run, held over the pilot's setting the menus restored.
  void override_flight_model(bool beginner) noexcept;
  audio::music_cue music() const noexcept;
  void advance(double seconds);
  void begin_ending(graphics::indexed_framebuffer const &backdrop, std::array<render::rgba_pixel, 16> const &colours);
  void character(uint32_t codepoint);
  bool editing_name() const noexcept;
  // Whether a page asks, since last asked itself, for the keys a device with none of its own shows to type with.
  bool take_typing() noexcept;
  // Whether the page asks for a number, typed in digits: a training value or a documentation chapter.
  bool asking_number() const noexcept;
  bool take_finish();
  bool take_abort();
  bool take_map();
  void abort_sortie();
  void leave_sortie();
  void show_radio(resources::radio_notice notice, render::framebuffer const &backdrop, bool enter_map = false);
  void finish_sortie(sortie_statistics const &result, pilot_record const *previous = nullptr, pilot_record const *previous_theatre = nullptr);
  void command(interface_command command);
  void begin_flight();
  void finish_editing();
  void finish_two_players();
  // Pauses a flight in its menu, which tells what is left to do in its world and what ending it as it stands would score.
  void show_menu(world::theatre const *flown_over = nullptr, sortie_statistics const &so_far = {});
  // The tower's briefing of an airfield. Only from an aircraft may one start at a mission, but for an errand on foot.
  void show_intelligence(world::theatre const &world, unsigned int airfield = tower_briefing::central_airfield, bool aboard = true);
  void show_current_score(sortie_statistics const &result, std::string_view practised = {});
  void show_boss();
  std::optional<world::mission_start> take_relocation();
  void show_flight_help();
  void ask_to_end_sortie();
  void show_outcome(unsigned int index);
  void render(render::framebuffer &target) const;
  std::optional<launch_request> take_launch();
  bool in_flight() const noexcept;
  // The heading or title of the screen last drawn, for the window's title; empty on screens drawn without one.
  std::string_view screen_title() const noexcept;
  // All that the page last drawn says, a line for each of its words, on those that aren't the original's and on the radio.
  std::string_view page_words() const noexcept;
  bool quitting() const noexcept;
  // Whether Escape does anything on the page: a phone's main menu has nothing before it.
  bool goes_back() const noexcept;
  // Whether the page is one of the original's pictures, which a tap anywhere goes on from, and one of several that Escape
  // passes over at once.
  bool shows_picture() const noexcept;
  bool skips() const noexcept;
  interface_page current_page() const noexcept;
};

} // namespace corncob::game
