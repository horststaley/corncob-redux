#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "graphics/chase_hud.h"
#include "graphics/scene.h"
#include "graphics/stroke_lettering.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

namespace flight = corncob::flight;
namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool same_colour(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

std::string file_text(std::filesystem::path const &path) {
  std::ifstream input{path};
  return {std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

void preference_checks(std::filesystem::path const &scratch) {
  /// The HUD is on unless turned off, though a renderer draws none until told to; it saves with the other settings and
  /// toggles from its row in Options, after Ground texture
  require(!graphics::scene_settings{}.chase_hud, "a renderer draws the HUD without being told to");
  require(game::preferences{}.scene.chase_hud, "the HUD is not on by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\nsustained_fire 1\n";
  }
  auto old{game::preferences::load(scratch / "legacy.cfg")};
  require(old.scene.chase_hud && old.sustained_fire, "an older settings file turned the HUD off");
  old.save(scratch / "on.cfg");
  require(file_text(scratch / "on.cfg").contains("\nchase_hud 1\n"), "the HUD was not saved on");
  old.scene.chase_hud = false;
  old.save(scratch / "off.cfg");
  require(file_text(scratch / "off.cfg").contains("\nchase_hud 0\n"), "the HUD was not saved off");
  auto const reloaded{game::preferences::load(scratch / "off.cfg")};
  require(!reloaded.scene.chase_hud && reloaded.sustained_fire && reloaded.scene.haze, "the HUD turned off was not read back, or another setting was lost");
  require(game::preferences::load(scratch / "on.cfg").scene.chase_hud, "the HUD saved on was not read back");

  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 22; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(!front.options().scene.chase_hud && !game::preferences::load(scratch / "redux.cfg").scene.chase_hud, "Options did not turn the HUD off and save it");
  auto const &scene{front.options().scene};
  require(!front.options().sustained_fire && !scene.ground_texture && !scene.living_people && !scene.replacement_models && !scene.haze
            && scene.renderer == graphics::renderer_kind::cpu,
          "the HUD's option changed another setting");
  front.command(game::interface_command::accept);
  require(front.options().scene.chase_hud && game::preferences::load(scratch / "redux.cfg").scene.chase_hud, "Options did not turn the HUD on again");
  front.command(game::interface_command::previous);
  require(!front.options().scene.chase_hud, "Left did not turn the HUD off");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void reading_checks() {
  /// The HUD reads what the panel's dials show: a hundred miles an hour to each of the airspeed dial's five numerals, and
  /// a hundred feet to each turn of the altimeter's long hand
  flight::aircraft_state aircraft{};
  auto readings{graphics::read_hud(aircraft)};
  require(readings.airspeed == 0 && readings.altitude == 0, "an aircraft at rest on the ground reads something");
  aircraft.body_velocity.x = 19'648 / 4;
  aircraft.position.z = 720 + 3050 * 25;
  readings = graphics::read_hud(aircraft);
  require(std::abs(readings.airspeed - 125) < 1e-9 && std::abs(readings.altitude - 2500) < 1e-9, "the HUD reads differently from the panel's dials");
  aircraft.variant = flight::aircraft_variant::experimental;
  require(std::abs(graphics::read_hud(aircraft).airspeed - 500) < 1e-9, "the experimental aircraft's airspeed is not four times the airflow's");
  aircraft.body_velocity.x = -300;
  aircraft.position.z = 100;
  readings = graphics::read_hud(aircraft);
  require(readings.airspeed == 0 && readings.altitude == 0, "flying backwards or below the ground reads below nothing");
}

struct box {
  double left;
  double top;
  double right;
  double bottom;
};

box extent(std::span<graphics::hud_stroke const> const strokes) {
  box result{1e9, 1e9, -1e9, -1e9};
  for(auto const &stroke : strokes) {
    for(auto const &point : {stroke.from, stroke.to}) {
      result.left = std::min(result.left, point.x);
      result.top = std::min(result.top, point.y);
      result.right = std::max(result.right, point.x);
      result.bottom = std::max(result.bottom, point.y);
    }
  }
  return result;
}

void layout_checks() {
  /// The airspeed's box sits left of the view's middle and the altitude's right of it, clear of the middle, within the
  /// view at any shape, and the same size relative to it at any size; only the numbers move
  auto same{[](graphics::hud_stroke const &a, graphics::hud_stroke const &b){
    return a.from.x == b.from.x && a.from.y == b.from.y && a.to.x == b.to.x && a.to.y == b.to.y;
  }};
  for(auto const &view : {graphics::clip_rectangle{0, 0, 640, 350}, graphics::clip_rectangle{0, 0, 1920, 1080}, graphics::clip_rectangle{0, 0, 1024, 768},
                          graphics::clip_rectangle{0, 0, 3440, 1440}, graphics::clip_rectangle{0, 0, 320, 200}}) {
    auto const slow{graphics::lay_out_hud({.airspeed{8}, .altitude{0}}, view)};
    auto const fast{graphics::lay_out_hud({.airspeed{2888}, .altitude{88'880}}, view)};
    require(!slow.strokes.empty() && fast.strokes.size() > slow.strokes.size(), "longer numbers drew no more strokes");
    require(slow.half_width >= 0.5 && slow.edge >= 1, "the HUD's strokes are finer than a pixel");
    double const middle{(view.left + view.right) * 0.5};
    double const unit{graphics::hud_scale * std::min((view.right - view.left) / 640.0, (view.bottom - view.top) / 350.0)};
    for(auto const *drawing : {&slow, &fast}) {
      auto const all{extent(drawing->strokes)};
      double const reach{drawing->half_width + drawing->edge};
      require(all.left - reach >= view.left && all.right + reach <= view.right && all.top - reach >= view.top && all.bottom + reach <= view.bottom,
              "the HUD reaches outside its view");
      for(auto const &stroke : drawing->strokes) {
        require(std::min(std::abs(stroke.from.x - middle), std::abs(stroke.to.x - middle)) >= 100 * unit, "the HUD reaches the middle of the view, where the aircraft is");
        require((stroke.from.x < middle) == (stroke.to.x < middle), "a stroke crosses the view's middle");
      }
    }
    // Each readout's box comes first, five lines, then its number; the boxes are the same whatever they read.
    std::vector<graphics::hud_stroke> left;
    std::vector<graphics::hud_stroke> right;
    for(auto const &stroke : fast.strokes) (stroke.from.x < middle ? left : right).push_back(stroke);
    require(left.size() > 5 && right.size() > 5 && same(left.front(), slow.strokes.front()), "the airspeed's box moved with its reading");
    auto const speed_box{extent(std::span{left}.first(5))};
    auto const speed_number{extent(std::span{left}.subspan(5))};
    auto const altitude_box{extent(std::span{right}.first(5))};
    auto const altitude_number{extent(std::span{right}.subspan(5))};
    // Below the original display's size the lettering is a few pixels high, and may touch the box's lines.
    for(auto const &[frame, number] : {std::pair{speed_box, speed_number}, std::pair{altitude_box, altitude_number}}) {
      double const clear{unit >= 1 ? 1.0 : 0.0};
      require(number.left >= frame.left + clear && number.right <= frame.right - clear && number.top >= frame.top + clear && number.bottom <= frame.bottom - clear,
              "a number does not fit its box");
    }
    // The boxes mirror each other about the middle, but for the widths of their numbers, to within the pixel each is placed on.
    require(std::abs((middle - speed_box.right) - (altitude_box.left - middle)) <= 1 && std::abs(speed_box.top - altitude_box.top) < 1e-9
              && std::abs(speed_box.bottom - altitude_box.bottom) < 1e-9, "the two readouts are not level and evenly placed");
  }
  // A number keeps its last digit in place as it grows.
  graphics::clip_rectangle const view{0, 0, 1280, 700};
  auto const one{graphics::lay_out_hud({.airspeed{8}, .altitude{0}}, view)};
  auto const three{graphics::lay_out_hud({.airspeed{888}, .altitude{0}}, view)};
  auto right_end{[](graphics::hud_drawing const &drawing){
    std::vector<graphics::hud_stroke> number;
    for(size_t i{5}; i != drawing.strokes.size() && drawing.strokes[i].from.x < 640; ++i) number.push_back(drawing.strokes[i]);
    return extent(number).right;
  }};
  require(right_end(one) < 640 && std::abs(right_end(one) - right_end(three)) < 1e-9, "the airspeed's last digit moved as the number grew");
  // The sight is a cross of four arms, open at its middle, on the pixel it is asked for, and the last thing laid out;
  // the gunsight's size setting scales it, and nothing else.
  graphics::panel_point const place{701.25, 233.75};
  auto const sighted{graphics::lay_out_hud({.airspeed{8}, .altitude{0}}, view, place)};
  auto const larger{graphics::lay_out_hud({.airspeed{8}, .altitude{0}}, view, place, 2.0)};
  require(sighted.strokes.size() == one.strokes.size() + 4 && larger.strokes.size() == sighted.strokes.size(), "the sight is not four strokes");
  require(std::ranges::equal(std::span{sighted.strokes}.first(one.strokes.size()), one.strokes, same)
            && std::ranges::equal(std::span{larger.strokes}.first(one.strokes.size()), one.strokes, same), "the sight moved or resized the readouts");
  auto const arms{std::span{sighted.strokes}.last(4)};
  auto const cross{extent(arms)};
  auto const large_cross{extent(std::span{larger.strokes}.last(4))};
  require(std::abs((cross.left + cross.right) * 0.5 - 701.5) < 1e-9 && std::abs((cross.top + cross.bottom) * 0.5 - 233.5) < 1e-9, "the sight is not centred on the pixel the rounds go to");
  require(std::abs((cross.right - cross.left) - (cross.bottom - cross.top)) < 1e-9 && cross.right - cross.left > 10, "the sight's arms are not alike");
  require(std::abs((large_cross.right - large_cross.left) - 2 * (cross.right - cross.left)) < 1e-9, "the gunsight's size setting did not scale the sight");
  for(auto const &arm : arms) {
    double const gap{std::min(std::hypot(arm.from.x - 701.5, arm.from.y - 233.5), std::hypot(arm.to.x - 701.5, arm.to.y - 233.5))};
    require(gap > sighted.half_width + sighted.edge + 1 && (arm.from.x == arm.to.x || arm.from.y == arm.to.y), "the sight's middle is not open, or an arm is askew");
  }
}

void guide_layout_checks() {
  /// A walker's guide is along the view's top at any shape, its words drawn whole, and its arrow points the way it gives
  double constexpr quarter{std::numbers::pi / 2};
  for(auto const &view : {graphics::clip_rectangle{0, 0, 640, 350}, graphics::clip_rectangle{0, 0, 2868, 1320}, graphics::clip_rectangle{0, 0, 1024, 768}, graphics::clip_rectangle{0, 0, 320, 200}}) {
    for(std::string const words : {"PRESENTS LEFT: 8", "TAKE THEM TO THE TREE", "FIND THE SAUCER", "PLANT YOUR CHARGE", "GET CLEAR", "SET IT OFF", "TOO FAR OFF: SET IT OFF"}) {
      require(std::ranges::all_of(words, [](char const letter){return letter == ' ' || !graphics::stroke_glyph(letter).empty();}), "a guide's letter isn't drawn");
      auto const alone{graphics::lay_out_guide({.words{words}, .towards{}}, view)};
      auto const all{extent(alone.strokes)};
      double const reach{alone.half_width + alone.edge};
      double const middle{(view.left + view.right) * 0.5};
      require(alone.plate && all.left - reach > view.left && all.right + reach < view.right && all.top - reach >= view.top && all.bottom + reach <= view.top + graphics::guide_depth * std::min(view.right / 640.0, view.bottom / 350.0), "a guide's words aren't along the top of the view");
      require(std::abs(all.left + all.right - 2 * middle) < view.right * 0.02, "a guide's words aren't in the middle");
      for(int turn{-3}; turn != 5; ++turn) {
        double const bearing{turn * quarter / 2};
        auto const guide{graphics::lay_out_guide({.words{words}, .towards{{.bearing{bearing}, .steps{1'234}}}}, view)};
        auto const line{extent(guide.strokes)};
        require(guide.strokes.size() > alone.strokes.size() + 3 && line.left - reach > view.left && line.right + reach < view.right && line.top - reach >= view.top
          && line.bottom + reach <= view.top + graphics::guide_depth * std::min(view.right / 640.0, view.bottom / 350.0), "a guide hasn't its arrow and its steps, or leaves its line");
        for(auto const &[drawn, within] : {std::pair{&alone, all}, std::pair{&guide, line}}) {
          auto const &plate{*drawn->plate};
          double const half{drawn->plate_half_width};
          require(plate.from.x - half * 0.5 <= within.left && plate.to.x + half * 0.5 >= within.right && plate.from.y - half < within.top && plate.from.y + half > within.bottom,
                  "a guide's plate isn't behind all of it");
          require(plate.from.x - half - 1.5 > view.left && plate.to.x + half + 1.5 < view.right && plate.from.y - half - 1.5 >= view.top - 1e-9
            && plate.from.y + half + 1.5 <= view.top + graphics::guide_depth * std::min(view.right / 640.0, view.bottom / 350.0) + 1e-9, "a guide's plate leaves its line");
        }
        // as far down as it is asked to be, and otherwise the same
        auto const lower{graphics::lay_out_guide({.words{words}, .towards{{.bearing{bearing}, .steps{1'234}}}, .from_top{0.25}}, view)};
        require(lower.strokes.size() == guide.strokes.size() && std::abs(extent(lower.strokes).top - line.top - view.bottom * 0.25) < 1e-6 && extent(lower.strokes).left == line.left, "a guide isn't as far down as it is asked to be");
        // the shaft, from the tip, is the first stroke after the words
        auto const &shaft{guide.strokes[alone.strokes.size()]};
        double const length{std::hypot(shaft.to.x - shaft.from.x, shaft.to.y - shaft.from.y)};
        require(std::abs((shaft.to.x - shaft.from.x) / length - std::sin(bearing)) < 1e-6 && std::abs((shaft.to.y - shaft.from.y) / length - std::cos(bearing)) < 1e-6, "a guide's arrow points elsewhere");
      }
    }
  }
}

void guide_drawing_checks() {
  /// The gold is whole, and whatever is round it is dark, over snow, a lit window or a red awning; and the layer over views kept on
  /// the graphics card, blended as the card blends it, looks as drawing over the frame does
  auto const guide{graphics::lay_out_guide({.words{"PRESENTS LEFT: 8"}, .towards{{.bearing{0.4}, .steps{57}}}, .from_top{0.25}}, {0, 0, 956, 440})};
  auto const near{[](uint8_t const a, uint8_t const b){return std::abs(a - b) <= 1;}};
  for(auto const &behind : {render::rgba_pixel{255, 255, 255}, render::rgba_pixel{255, 255, 85}, render::rgba_pixel{255, 85, 85}}) {
    render::framebuffer direct{.width{956}, .height{440}, .pixels{std::vector<render::rgba_pixel>(956 * 440, behind)}};
    graphics::draw_hud(direct, guide, graphics::guide_gold, 255, false, 0, 440);
    render::framebuffer layer{.width{956}, .height{440}, .pixels{std::vector<render::rgba_pixel>(956 * 440, render::rgba_pixel{0, 0, 0, 0})}};
    for(int top{0}; top < 440; top += 37) graphics::draw_hud(layer, guide, graphics::guide_gold, 255, true, top, top + 37);
    unsigned int gold{0};
    for(size_t i{0}; i != direct.pixels.size(); ++i) {
      auto const &pixel{direct.pixels[i]};
      auto const &over{layer.pixels[i]};
      require(near(pixel.red, graphics::hud_blend(behind.red, over.red, over.alpha)) && near(pixel.green, graphics::hud_blend(behind.green, over.green, over.alpha))
        && near(pixel.blue, graphics::hud_blend(behind.blue, over.blue, over.alpha)), "a layered guide differs from one drawn over the frame");
      if(same_colour(pixel, graphics::guide_gold)) ++gold;
      double const x{static_cast<double>(i % 956) + 0.5};
      double const y{static_cast<double>(i / 956) + 0.5};
      bool const on_plate{x > guide.plate->from.x && x < guide.plate->to.x && std::abs(y - guide.plate->from.y) < guide.plate_half_width - 1};
      double nearest{1e9};
      for(auto const &stroke : guide.strokes) {
        double const dx{stroke.to.x - stroke.from.x};
        double const dy{stroke.to.y - stroke.from.y};
        double const squared{dx * dx + dy * dy};
        double const along{squared > 0 ? std::clamp(((x - stroke.from.x) * dx + (y - stroke.from.y) * dy) / squared, 0.0, 1.0) : 0.0};
        nearest = std::min(nearest, std::hypot(x - stroke.from.x - along * dx, y - stroke.from.y - along * dy));
      }
      if(on_plate && nearest > guide.half_width + 0.5) require(pixel.red < 130 && pixel.green < 130 && pixel.blue < 130, "the picture shows too light round a guide's letters");
      if(!on_plate && (std::abs(y - guide.plate->from.y) > guide.plate_half_width + 1.5)) require(same_colour(pixel, behind), "a guide's plate goes beyond its edge");
    }
    require(gold > 300, "a guide's letters aren't whole over its plate");
  }
}

void mirror_layout_checks() {
  /// The mirror's box is half as wide as the view, in the middle along its bottom edge, lower than the cockpit's rear view
  /// in proportion; the HUD frames it, and leaves out a sight that would lie over it
  auto same{[](graphics::hud_stroke const &a, graphics::hud_stroke const &b){
    return a.from.x == b.from.x && a.from.y == b.from.y && a.to.x == b.to.x && a.to.y == b.to.y;
  }};
  for(auto const &view : {graphics::clip_rectangle{0, 0, 640, 350}, graphics::clip_rectangle{0, 0, 1920, 1080}, graphics::clip_rectangle{0, 0, 1024, 768},
                          graphics::clip_rectangle{0, 0, 3440, 1440}, graphics::clip_rectangle{0, 0, 320, 200}}) {
    auto const glass{graphics::hud_mirror_bounds(view)};
    int const width{view.right - view.left};
    double const pixel{std::min(width / 640.0, (view.bottom - view.top) / 350.0)};
    require(glass.right - glass.left == width / 2 && std::abs((glass.left + glass.right) - width) <= 1, "the mirror is not half the view's width, in its middle");
    require(glass.bottom < view.bottom && view.bottom - glass.bottom <= 8 * pixel + 1 && glass.top > (view.top + view.bottom) / 2, "the mirror is not along the view's bottom edge");
    double const height{(glass.bottom - glass.top) / pixel};
    require(height > 60 && height < 91, "the mirror is not a little lower than the cockpit's rear view");
    // Wider for its height than the cockpit's, 304 by 91.
    require((glass.right - glass.left) * 91 > (glass.bottom - glass.top) * 304, "the mirror is not a narrow box");
    graphics::hud_readings const readings{.airspeed{165}, .altitude{940}};
    auto const plain{graphics::lay_out_hud(readings, view)};
    auto const framed{graphics::lay_out_hud(readings, view, std::nullopt, 1.0, true)};
    require(framed.strokes.size() == plain.strokes.size() + 4 && std::ranges::equal(std::span{framed.strokes}.first(plain.strokes.size()), plain.strokes, same),
            "the mirror's frame is not four strokes after the readouts");
    auto const frame{extent(std::span{framed.strokes}.last(4))};
    require(frame.left == glass.left - 0.5 && frame.top == glass.top - 0.5 && frame.right == glass.right + 0.5 && frame.bottom == glass.bottom + 0.5,
            "the mirror's frame does not run just outside its picture");
    // A sight above the mirror shows; one over it, as in a steep dive, does not.
    graphics::panel_point const above{width * 0.5, view.top + (view.bottom - view.top) * 0.3};
    graphics::panel_point const over{width * 0.5, (glass.top + glass.bottom) * 0.5};
    require(graphics::lay_out_hud(readings, view, above, 1.0, true).strokes.size() == framed.strokes.size() + 4, "the mirror hid a sight clear of it");
    require(graphics::lay_out_hud(readings, view, over, 1.0, true).strokes.size() == framed.strokes.size(), "the sight was drawn over the mirror");
    require(graphics::lay_out_hud(readings, view, over).strokes.size() == plain.strokes.size() + 4, "a sight was hidden with no mirror to hide it");
  }
}

void drawing_checks() {
  /// Strokes draw their green over a frame with a darker edge, within their reach; a layer over views kept on the
  /// graphics card takes pixels that, blended as the card blends them, give exactly what drawing over the frame does
  graphics::hud_drawing const drawing{graphics::lay_out_hud({.airspeed{165}, .altitude{12'940}}, {0, 0, 2560, 1400})};
  render::rgba_pixel const sand{235, 245, 210};
  render::framebuffer direct{.width{2560}, .height{1400}, .pixels{std::vector<render::rgba_pixel>(2560 * 1400, sand)}};
  // Drawn in bands, as the frame's threads draw it.
  for(int top{0}; top < 1400; top += 37) graphics::draw_hud(direct, drawing, graphics::hud_green, 255, false, top, top + 37);
  render::framebuffer whole{.width{2560}, .height{1400}, .pixels{std::vector<render::rgba_pixel>(2560 * 1400, sand)}};
  graphics::draw_hud(whole, drawing, graphics::hud_green, 255, false, 0, 1400);
  require(std::ranges::equal(direct.pixels, whole.pixels, same_colour), "the HUD differs when drawn in bands");
  unsigned int green{0};
  unsigned int darkened{0};
  for(size_t i{0}; i != direct.pixels.size(); ++i) {
    auto const &pixel{direct.pixels[i]};
    require(pixel.alpha == 255, "drawing over a frame changed its alpha");
    if(same_colour(pixel, sand)) continue;
    double const x{static_cast<double>(i % 2560) + 0.5};
    double const y{static_cast<double>(i / 2560) + 0.5};
    double nearest{1e9};
    for(auto const &stroke : drawing.strokes) {
      double const dx{stroke.to.x - stroke.from.x};
      double const dy{stroke.to.y - stroke.from.y};
      double const squared{dx * dx + dy * dy};
      double const along{squared > 0 ? std::clamp(((x - stroke.from.x) * dx + (y - stroke.from.y) * dy) / squared, 0.0, 1.0) : 0.0};
      nearest = std::min(nearest, std::hypot(x - stroke.from.x - along * dx, y - stroke.from.y - along * dy));
    }
    require(nearest < drawing.half_width + drawing.edge + 0.5, "the HUD changed a pixel beyond its strokes' reach");
    if(same_colour(pixel, graphics::hud_green)) ++green;
    if(pixel.red < sand.red && pixel.green < sand.green && pixel.blue <= sand.blue && pixel.green < 200) ++darkened;
  }
  require(green > 300 && darkened > 300, "the HUD drew too little of its green, or of its dark edge");
  // A layer starts clear where the views show, and opaque where the processor has already drawn, as a gunsight is.
  render::framebuffer layer{.width{2560}, .height{1400}, .pixels{std::vector<render::rgba_pixel>(2560 * 1400, render::rgba_pixel{0, 0, 0, 0})}};
  render::rgba_pixel const sight{170, 170, 170};
  // Ten columns of it, through the middle of the airspeed's box.
  auto const boxed{extent(std::span{drawing.strokes}.first(5))};
  auto const column{static_cast<size_t>((boxed.left + boxed.right) * 0.5)};
  auto sighted{[column](size_t const i){return i % 2560 >= column && i % 2560 < column + 10;}};
  render::framebuffer under{direct};
  for(size_t i{0}; i != layer.pixels.size(); ++i) {
    under.pixels[i] = sighted(i) ? sight : sand;
    if(sighted(i)) layer.pixels[i] = sight;
  }
  direct = under;
  graphics::draw_hud(direct, drawing, graphics::hud_green, 255, false, 0, 1400);
  graphics::draw_hud(layer, drawing, graphics::hud_green, 255, true, 0, 1400);
  unsigned int partial{0};
  unsigned int over_sight{0};
  for(size_t i{0}; i != layer.pixels.size(); ++i) {
    auto const &over{layer.pixels[i]};
    auto shown{under.pixels[i]};
    if(sighted(i)) {
      require(over.alpha == 255, "the HUD made a pixel the processor drew show the views");
      shown = over;
      if(!same_colour(over, sight)) ++over_sight;
    } else if(over.alpha != 0) {
      shown.red = graphics::hud_blend(shown.red, over.red, over.alpha);
      shown.green = graphics::hud_blend(shown.green, over.green, over.alpha);
      shown.blue = graphics::hud_blend(shown.blue, over.blue, over.alpha);
      if(over.alpha != 255) ++partial;
    }
    require(same_colour(shown, direct.pixels[i]), "a layered HUD pixel, blended as the card blends it, differs from the HUD drawn over the frame");
  }
  require(partial > 300 && over_sight > 10, "the layer took no partly covering pixels, or the HUD missed what the processor had drawn");
  // A faded palette fades the HUD with it, to nothing at black.
  render::framebuffer faded{under};
  graphics::draw_hud(faded, drawing, graphics::hud_green, 0, false, 0, 1400);
  require(std::ranges::equal(faded.pixels, under.pixels, same_colour), "the HUD shows on a frame faded to black");
  graphics::draw_hud(faded, drawing, graphics::hud_green, 128, false, 0, 1400);
  require(!std::ranges::equal(faded.pixels, under.pixels, same_colour) && std::ranges::none_of(faded.pixels, [](auto const &pixel){return same_colour(pixel, graphics::hud_green);}),
          "a half-faded HUD is missing or at full strength");
}

render::framebuffer render_with(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, world::theatre const &theatre, graphics::camera const &eye,
                                graphics::scene_settings settings, render::video_size const size, bool const flying = true,
                                render::video_mode const video = render::video_mode::ega) {
  settings.resolution = size;
  graphics::scene_renderer renderer{geometry, cockpit, video};
  renderer.configure(settings);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  flight::aircraft_state aircraft{};
  aircraft.position.z = 60'000;
  aircraft.body_velocity.x = 6000;
  graphics::instrument_telemetry const telemetry{.aircraft{aircraft}, .controls{}};
  render::framebuffer output;
  renderer.render(theatre, eye, 0, 0, random, output, flying ? &telemetry : nullptr);
  return output;
}

void rendering_checks() {
  /// The renderer draws the HUD over the third-person view of an aircraft flown, and nowhere else: changing only pixels
  /// its strokes reach, the same however many threads draw, in greys on the monochrome display
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const theatre{world::load_theatre("white_sands")};
  graphics::camera const chase{
    .position{-460'000, -8'000, 12'000},
    .attitude{.heading{16'384}, .pitch{0}, .roll{0}},
    .cockpit{false},
    .rear_view{false},
    .external{true},
  };
  graphics::scene_settings off;
  auto on{off};
  on.chase_hud = true;
  for(auto const &[size, haze] : {std::pair{render::video_size{640, 350}, false}, std::pair{render::video_size{1280, 700}, false},
                                  std::pair{render::video_size{1366, 768}, true}}) {
    off.haze = on.haze = haze;
    auto const plain{render_with(geometry, cockpit, theatre, chase, off, size)};
    auto const shown{render_with(geometry, cockpit, theatre, chase, on, size)};
    flight::aircraft_state aircraft{};
    aircraft.position.z = 60'000;
    aircraft.body_velocity.x = 6000;
    auto const drawing{graphics::lay_out_hud(graphics::read_hud(aircraft), {0, 0, static_cast<int>(size.width), static_cast<int>(size.height)})};
    auto const reach{extent(drawing.strokes)};
    double const margin{drawing.half_width + drawing.edge + 1};
    unsigned int changed{0};
    unsigned int green{0};
    for(size_t i{0}; i != plain.pixels.size(); ++i) {
      if(same_colour(plain.pixels[i], shown.pixels[i])) continue;
      ++changed;
      double const x{static_cast<double>(i % size.width)};
      double const y{static_cast<double>(i / size.width)};
      require(x >= reach.left - margin && x <= reach.right + margin && y >= reach.top - margin && y <= reach.bottom + margin, "the HUD changed a pixel away from its readouts");
      if(same_colour(shown.pixels[i], graphics::hud_green)) ++green;
    }
    std::cout << size.width << 'x' << size.height << (haze ? " with haze" : "") << ": the HUD changed " << changed << " pixels, " << green << " of them to its green\n";
    require(changed > 200 && green > 30, "the renderer drew no HUD over the third-person view");
  }
  off.haze = on.haze = false;
  // Every thread count draws the same picture.
  on.render_threads = 1;
  auto const one{render_with(geometry, cockpit, theatre, chase, on, {1280, 700})};
  for(unsigned int const threads : {3u, 7u}) {
    on.render_threads = threads;
    require(std::ranges::equal(one.pixels, render_with(geometry, cockpit, theatre, chase, on, {1280, 700}).pixels, same_colour), "the HUD differs between thread counts");
  }
  on.render_threads = 0;
  // The monochrome display stays in greys, and still shows it.
  auto const mono{render_with(geometry, cockpit, theatre, chase, on, {1280, 700}, true, render::video_mode::hercules)};
  require(std::ranges::all_of(mono.pixels, [](auto const &p){return p.red == p.green && p.green == p.blue;}), "the monochrome display showed the HUD's green");
  require(!std::ranges::equal(mono.pixels, render_with(geometry, cockpit, theatre, chase, off, {1280, 700}, true, render::video_mode::hercules).pixels, same_colour),
          "the monochrome display showed no HUD");
  // Nothing is drawn from the cockpit, from another outside camera, on the map, or when nobody flies.
  auto same_with_and_without{[&](graphics::camera const &eye, bool const flying){
    return std::ranges::equal(render_with(geometry, cockpit, theatre, eye, off, {1280, 700}, flying).pixels,
                              render_with(geometry, cockpit, theatre, eye, on, {1280, 700}, flying).pixels, same_colour);
  }};
  auto seated{chase};
  seated.cockpit = true;
  seated.external = false;
  auto outside{chase};
  outside.external = false;
  auto mapped{chase};
  mapped.map_mode = true;
  mapped.map_position = mapped.position;
  require(same_with_and_without(seated, true), "the HUD drew over the cockpit's view");
  require(same_with_and_without(outside, true), "the HUD drew over a view that is not the third-person view");
  require(same_with_and_without(mapped, true), "the HUD drew over the map");
  require(same_with_and_without(chase, false), "the HUD drew with nobody flying");
  // The HUD's sight takes the gunsight's place, in the HUD's green, where the gunsight would be: here the view's middle.
  auto aiming{chase};
  aiming.gunsight = true;
  auto const grey_sight{render_with(geometry, cockpit, theatre, aiming, off, {1280, 700})};
  auto const no_sight{render_with(geometry, cockpit, theatre, chase, off, {1280, 700})};
  auto const green_sight{render_with(geometry, cockpit, theatre, aiming, on, {1280, 700})};
  auto const hud_alone{render_with(geometry, cockpit, theatre, chase, on, {1280, 700})};
  auto const first_grey{std::ranges::mismatch(grey_sight.pixels, no_sight.pixels, same_colour).in1};
  require(first_grey != grey_sight.pixels.end(), "the gunsight was not drawn without the HUD");
  auto const grey{*first_grey};
  unsigned int crossed{0};
  unsigned int green{0};
  box reach{1e9, 1e9, -1e9, -1e9};
  for(size_t i{0}; i != green_sight.pixels.size(); ++i) {
    auto const &pixel{green_sight.pixels[i]};
    if(same_colour(pixel, hud_alone.pixels[i])) continue;
    ++crossed;
    require(!same_colour(pixel, grey), "the gunsight was drawn under the HUD's sight");
    if(same_colour(pixel, graphics::hud_green)) ++green;
    reach.left = std::min(reach.left, static_cast<double>(i % 1280));
    reach.right = std::max(reach.right, static_cast<double>(i % 1280));
    reach.top = std::min(reach.top, static_cast<double>(i / 1280));
    reach.bottom = std::max(reach.bottom, static_cast<double>(i / 1280));
  }
  require(crossed > 60 && green > 20, "the HUD drew no sight in the gunsight's place");
  require(std::abs((reach.left + reach.right + 1) * 0.5 - 640) <= 1 && std::abs((reach.top + reach.bottom + 1) * 0.5 - 350) <= 1 && reach.right - reach.left < 60,
          "the HUD's sight is not where the gunsight would be");
  require(same_colour(green_sight.pixels[350 * 1280 + 640], hud_alone.pixels[350 * 1280 + 640]), "the HUD's sight is not open at its middle");
  // The mirror: a picture of what is behind the aircraft, from the pilot's seat, exactly as a view looking back from
  // there at the mirror's size shows it, over the bottom of the view, within the HUD's frame; nothing else changes.
  auto mirrored{chase};
  mirrored.mirror = true;
  auto const with_mirror{render_with(geometry, cockpit, theatre, mirrored, on, {1280, 700})};
  auto const glass{graphics::hud_mirror_bounds({0, 0, 1280, 700})};
  flight::aircraft_state flown{};
  flown.position.z = 60'000;
  graphics::camera const behind{
    .position{maths::world_position{flown.position}},
    .attitude{flown.attitude},
    .cockpit{false},
    .rear_view{false},
    .rearward{true},
  };
  auto looking_back{off};
  looking_back.horizontal_fov = graphics::hud_mirror_fov;
  looking_back.render_threads = 1;
  auto const picture{render_with(geometry, cockpit, theatre, behind, looking_back,
                                 {static_cast<unsigned int>(glass.right - glass.left), static_cast<unsigned int>(glass.bottom - glass.top)}, false)};
  auto const framing{graphics::lay_out_hud({}, {0, 0, 1280, 700}, std::nullopt, 1.0, true)};
  int const border{static_cast<int>(std::ceil(framing.half_width + framing.edge + 1))};
  unsigned int shown_behind{0};
  unsigned int distinct{0};
  for(int y{0}; y != 700; ++y) {
    for(int x{0}; x != 1280; ++x) {
      auto const &pixel{with_mirror.pixels[static_cast<size_t>(y) * 1280 + static_cast<size_t>(x)]};
      bool const inside{x >= glass.left + border && x < glass.right - border && y >= glass.top + border && y < glass.bottom - border};
      bool const outside{x < glass.left - border || x >= glass.right + border || y < glass.top - border || y >= glass.bottom + border};
      if(outside) require(same_colour(pixel, hud_alone.pixels[static_cast<size_t>(y) * 1280 + static_cast<size_t>(x)]), "the mirror changed a pixel outside its frame");
      if(!inside) continue;
      auto const &expected{picture.pixels[static_cast<size_t>(y - glass.top) * picture.width + static_cast<size_t>(x - glass.left)]};
      require(same_colour(pixel, expected) && pixel.alpha == 255, "the mirror does not show the view looking back from the pilot's seat");
      ++shown_behind;
      if(!same_colour(pixel, hud_alone.pixels[static_cast<size_t>(y) * 1280 + static_cast<size_t>(x)])) ++distinct;
    }
  }
  require(shown_behind > 50'000 && distinct > 10'000, "the mirror shows too little, or only what was already there");
  // Looking back is not looking ahead: the same camera, not turned, shows something else.
  auto ahead{behind};
  ahead.rearward = false;
  require(!std::ranges::equal(picture.pixels, render_with(geometry, cockpit, theatre, ahead, looking_back, {picture.width, picture.height}, false).pixels, same_colour),
          "a view looking back shows what the view ahead does");
  // The mirror belongs to the HUD, and is the same however many threads draw the view around it.
  require(std::ranges::equal(render_with(geometry, cockpit, theatre, mirrored, off, {1280, 700}).pixels, no_sight.pixels, same_colour), "the mirror showed without the HUD");
  on.render_threads = 3;
  require(std::ranges::equal(render_with(geometry, cockpit, theatre, mirrored, on, {1280, 700}).pixels, with_mirror.pixels, same_colour),
          "the mirror differs between thread counts");
  on.render_threads = 0;
  // A frame faded to black shows none of it.
  auto dark{chase};
  dark.palette_brightness = 0;
  require(same_with_and_without(dark, true), "the HUD showed on a frame faded to black");
}

void flight_checks() {
  /// In the game's own third-person view the HUD follows the aircraft, and drawing it leaves the flight as it was
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const theatre{world::load_theatre("white_sands")};
  game::session plain{geometry, theatre};
  game::session shown{geometry, theatre};
  graphics::scene_settings settings;
  settings.resolution = {640, 350};
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.chase_hud = true;
  graphics::scene_renderer shown_renderer{geometry, cockpit};
  shown_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  shown_renderer.initialise(shown.camera().position, shown.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer shown_frame;
  unsigned int with_hud{0};
  unsigned int without_hud{0};
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{.aircraft{session.craft()}, .controls{}};
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto step{[&](game::input_state const &input){
    plain.advance(input, std::function_ref<void()>{[&]{draw(plain, plain_renderer, plain_frame);}});
    shown.advance(input, std::function_ref<void()>{[&]{
      draw(shown, shown_renderer, shown_frame);
      bool const same{std::ranges::equal(plain_frame.pixels, shown_frame.pixels, same_colour)};
      bool const expected{shown.render_camera().external && shown.player() == game::player_mode::in_aircraft};
      require(same != expected, "the HUD showed outside the third-person view of an aircraft flown, or was missing from it");
      ++(same ? without_hud : with_hud);
    }});
    auto const &a{plain.craft()};
    auto const &b{shown.craft()};
    require(a.position == b.position && a.velocity == b.velocity && a.attitude.heading == b.attitude.heading && a.attitude.pitch == b.attitude.pitch
              && a.attitude.roll == b.attitude.roll && plain.timer() == shown.timer() && plain.random_stream().seed() == shown.random_stream().seed()
              && plain.player() == shown.player(),
            "the HUD changed the flight");
  }};
  // On foot beside the aircraft, in the third-person view, then aboard, then back in the cockpit.
  for(auto *const session : {&plain, &shown}) session->press(game::action::third_person);
  for(unsigned int n{0}; n != 4; ++n) step({});
  require(!shown.render_camera().mirror, "the on-foot third-person view has a mirror");
  for(auto *const session : {&plain, &shown}) session->begin_scripted_flight({-400'000, -8'000, 30'000}, {.heading{32'768}}, 6000, 100, false, 7);
  for(unsigned int n{0}; n != 30; ++n) step({});
  // The rear view's key turns the third-person view's mirror off and on, as it does the cockpit's.
  require(shown.render_camera().mirror, "the third-person view of an aircraft flown has no mirror");
  auto const glass{graphics::hud_mirror_bounds({0, 0, 640, 350})};
  auto const middle{static_cast<size_t>((glass.top + glass.bottom) / 2) * 640 + 320};
  auto const mirrored{shown_frame};
  for(auto *const session : {&plain, &shown}) session->press(game::action::toggle_rear);
  require(!shown.render_camera().mirror, "the rear view's key left the mirror on");
  step({});
  unsigned int cleared{0};
  for(int y{glass.top}; y != glass.bottom; ++y) {
    for(int x{glass.left}; x != glass.right; ++x) {
      auto const i{static_cast<size_t>(y) * 640 + static_cast<size_t>(x)};
      require(same_colour(shown_frame.pixels[i], plain_frame.pixels[i]), "the mirror stayed in the frame once turned off");
      if(!same_colour(shown_frame.pixels[i], mirrored.pixels[i])) ++cleared;
    }
  }
  require(cleared > 2000 && middle < shown_frame.pixels.size(), "the mirror showed nothing to turn off");
  for(auto *const session : {&plain, &shown}) session->press(game::action::toggle_rear);
  require(shown.render_camera().mirror, "the rear view's key did not bring the mirror back");
  step({});
  for(auto *const session : {&plain, &shown}) session->press(game::action::first_person);
  for(unsigned int n{0}; n != 10; ++n) step({});
  std::cout << "White Sands: " << with_hud << " frames with the HUD, " << without_hud << " without\n";
  require(with_hud >= 30 && without_hud >= 10, "the flight showed the HUD in too few frames, or hid it in too few");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  // Three parts, each its own ctest entry so that none runs long on slow Debug builds.
  std::string const part{argc > 1 ? argv[1] : ""};
  if(part == "settings" && argc == 3) {
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    preference_checks(scratch);
    reading_checks();
    layout_checks();
    guide_layout_checks();
    guide_drawing_checks();
    mirror_layout_checks();
    drawing_checks();
    std::filesystem::remove_all(scratch);
    std::cout << "Third-person HUD settings, readings, layout and drawing checks passed\n";
  } else if(part == "rendering" && argc == 2) {
    rendering_checks();
    std::cout << "Third-person HUD rendering checks passed\n";
  } else if(part == "flight" && argc == 2) {
    flight_checks();
    std::cout << "Third-person HUD flight checks passed\n";
  } else {
    throw std::invalid_argument{"usage: chase_hud_checks settings <scratch directory> | rendering | flight"};
  }
  return EXIT_SUCCESS;
}
