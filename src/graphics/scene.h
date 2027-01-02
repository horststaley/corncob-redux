#pragma once

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include "maths/fixed.h"
#include "graphics/band_workers.h"
#include "graphics/chase_hud.h"
#include "graphics/control_surfaces.h"
#include "graphics/depth_raster.h"
#include "graphics/dust_smoke.h"
#include "graphics/full_colour.h"
#include "graphics/ground_shadow.h"
#include "graphics/ground_detail.h"
#include "graphics/instruments.h"
#include "graphics/living_people.h"
#include "graphics/prop_vapour.h"
#include "graphics/raster.h"
#include "graphics/sharp_instruments.h"
#include "graphics/snowfall.h"
#include "graphics/view_drawing.h"
#include "graphics/world_backend.h"
#include "render/framebuffer.h"
#include "resources/cockpit_mask.h"
#include "resources/geometry_bank.h"
#include "resources/replacement_models.h"
#include "world/world.h"

namespace corncob::graphics {

struct camera {
  maths::world_position position{0, 0, 720};
  maths::angles attitude;
  bool cockpit{true};
  bool rear_view{true};
  bool ground_detail{true};
  bool gunsight{false};
  bool map_mode{false};
  maths::world_position map_position{0, 0, 0};
  uint16_t orb_distortion{0};
  vec3<uint16_t> palette_phase{0, 0, 0};
  uint8_t palette_brightness{255};
  resources::particle_animation const *particles{nullptr};
  // A presentation-only copy: never inserted into the simulation or saved world.
  bool external{false};
  std::optional<world::placed_object> subject{};
  std::optional<maths::world_position> aim_point{};
  std::optional<player_presence> player{};
  std::optional<world::placed_object> body{};                                  // The player's walker or aircraft: in first person it casts a shadow, but is not drawn.
  std::optional<world::placed_object> rival{};                                 // With two players, the other's walker or occupied aircraft, neither of which is in the world.
  std::optional<player_presence> rival_player{};
  double elapsed{0};                                                           // Seconds of the session's game clock, which drift the clouds.
  std::optional<flown_aircraft> flown{};                                       // The aircraft the player flies, if any: its propeller disc and vapour.
  std::optional<aircraft_wake> wake{};                                         // The player's aircraft, which raises dust and trails smoke.
  std::optional<surface_demand> surfaces{};                                    // The aircraft the player flies or has left: where its controls hold its control surfaces.
  bool mirror{false};                                                          // The third-person view of an aircraft flown shows its rear-view mirror, if it shows its HUD.
  bool rearward{false};                                                        // The whole view looks back, as a mirror shows it: the third-person view's mirror is drawn so.
#ifndef N64
  std::optional<walking_guide> guide{};                                        // On an errand on foot: what the HUD says over the view.
#endif
};

struct render_statistics {
  unsigned int objects{0};
  unsigned int polygons{0};
  unsigned int lines{0};
  unsigned int discs{0};
};

enum class renderer_kind : uint8_t {
  cpu,
  gpu,
};

struct scene_settings {
  static double constexpr minimum_fov{30};
  static double constexpr maximum_fov{150};
  static double constexpr maximum_draw_distance{100000};
  static unsigned int constexpr original_ground_points{80};
  static unsigned int constexpr maximum_ground_points{20000};
  render::video_size resolution{1280, 700};
  double horizontal_fov{94.0};
  double draw_distance{0.0};                                                   // Kilometres; zero has no far plane.
  unsigned int ground_points{640};
  static double constexpr minimum_ground_range{0.25};
  static double constexpr maximum_ground_range{64.0};
  static double constexpr minimum_gunsight_size{0.5};
  static double constexpr maximum_gunsight_size{3.0};
  double gunsight_size{1.0};                                                   // Multiplier after scaling from the original 640x350 display.
  double ground_range{8.0};                                                    // Ground-field spread relative to the original altitude-scaled range.
  double simple_models{0};                                                     // N64 only: what reaches fewer pixels than this from its middle shows the original's model for middle distances.
  bool runway_detail{false};                                                   // Presentation only: runway joints, side stripes and edge lines.
  bool haze{false};                                                            // Presentation only: full-colour 3D view with distance haze and a sky gradient.
  bool sun_lighting{false};                                                    // Presentation only: polygon faces shaded by the sun.
  bool smooth_edges{false};                                                    // Presentation only: anti-aliased polygon, line and disc edges.
  bool glow{false};                                                            // Presentation only: a soft glow around the sun, fire and lights.
  bool living_people{false};                                                   // Presentation only: crew and the pilot as the original's flat figures, jointed and moving.
  renderer_kind renderer{renderer_kind::cpu};                                  // Presentation only: gpu draws the 3D views through an attached world_backend.
  bool replacement_models{false};                                              // Presentation only: the GPU renderer draws the fork's replacement models.
  static unsigned int constexpr maximum_render_threads{64};
  static unsigned int constexpr automatic_render_threads{8};                  // The most that 0 picks, however many cores there are.
  static unsigned int constexpr pixels_per_automatic_thread{131072};          // 0 picks a thread for at most each this many pixels.
  unsigned int render_threads{0};                                              // Threads drawing each 3D frame; 0 picks by cores and resolution. Not saved.
  // The number of threads that draw each frame.
  unsigned int drawing_threads() const noexcept;
  bool aircraft_shadows{false};                                                // Presentation only: aircraft, vehicle and walker shadows on the ground.
  bool building_shadows{false};                                                // Presentation only: shadows of buildings and other static objects.
  bool sharp_instruments{false};                                               // Presentation only: the cockpit's gauges drawn as shapes at the frame's resolution.
  bool clouds{false};                                                          // Presentation only: the GPU renderer draws a sparse layer of drifting cumulus.
  bool time_of_day_skies{false};                                               // Presentation only: the GPU renderer warms a low sun's sky and dims the stars.
  bool prop_vapour{false};                                                     // Presentation only: the GPU renderer draws propeller discs and wingtip vapour.
  bool dust_smoke{false};                                                      // Presentation only: the GPU renderer draws dust and smoke.
  bool ground_texture{false};                                                  // Presentation only: the GPU renderer draws a subtle texture on the flat ground.
  bool chase_hud{false};                                                       // Presentation only: the third-person view of an aircraft flown shows its green HUD.
  // Whether the 3D view is drawn in full colour; modern looks that draw into it turn it on.
  bool full_colour() const noexcept {return haze || sun_lighting || smooth_edges || glow;}
};
using view_parameters = perspective_view;
// Whether the GPU renderer draws the 3D views, the map aside: chosen, working, and not on the monochrome display.
bool gpu_draws(renderer_kind chosen, world_backend const *backend, render::video_mode video) noexcept;

// What glows, chosen by what it is rather than by how bright it is, so that white aircraft and runway paint never glow.
struct glow_rule {
  bool whole{false};                                                           // Everything it draws: the sun, explosions, burning fragments.
  bool fires{false};                                                           // Its yellow and red discs, which are fires on a wreck.
  uint8_t colour(resources::colour_reference reference, bool disc) const noexcept;
};
glow_rule object_glow(world::object_type type, resources::model_address model) noexcept;

class scene_renderer {
private:
  resources::geometry_bank &geometry;
  resources::cockpit_mask const &cockpit;
  render::video_mode video;
  scene_settings settings;
  std::vector<float> depth;
  std::vector<uint8_t> cloud_clearness;                                        // With shadows landing under clouds, dust or smoke, how much of each pixel shows through them.
  smoke_memory smoke_history;                                                  // With dust and smoke on, the touchdowns, explosions and path they remember.
  random_source visual_random;
  indexed_framebuffer indexed{};
  std::array<render::rgba_pixel, 16> palette{};
  render_statistics statistics;
  instrument_panel instruments;
  std::shared_ptr<indexed_framebuffer const> cockpit_panel;                    // The panel's own pixels, made once; shared by copies.
  std::vector<view_point> shape_points;                                        // A shape's corners or points, as draw_shapes works them out.
  std::vector<std::optional<double>> shape_depths;                             // And the depths of its polygon, lines or discs.
  std::vector<world::placed_object const *> present_objects;                   // The frame's objects present, as draw_frame finds them.
#ifdef N64
  // The frame's posed models, whose corners the RSP reads from memory after the frame is recorded: kept until the next
  // frame's scene starts, which the N64 starts only once the RSP has read them (rdp_backend::settle).
  std::vector<std::vector<resources::primitive>> posed_kept;
  std::unordered_map<resources::model_address, double> model_radii;            // How far each model drawn so far reaches from its origin.
  double model_radius(resources::model_address address);
  static bool out_of_view(double radius, view_point const &origin, std::span<view_parameters const> views) noexcept;
#endif
  std::vector<instrument_mark> panel_marks;                                    // The needles and marks the last frame's panel showed.
  std::shared_ptr<sharp_instruments const> sharp_dials;                       // Painted for the last frame size; shared by copies.
  ground_field detail;
  view_drawing drawing;
  std::shared_ptr<band_workers> workers;                                        // Shared by copies, which draw on the same thread.
  world_backend *backend{nullptr};
  std::optional<scene_settings> fallback;

  void draw_views(std::span<view_parameters const> views, maths::rotation const &rotation, colour_target *view_colour,
                  std::span<render::rgba_pixel const> sky);
  stride_state stride;
  stride_state rival_stride;
  wingtip_vapour vapour;                                                       // The flown aircraft's path, while the GPU draws its vapour.
  surface_motion surface_positions;                                            // The player's aircraft's control surfaces, while the GPU draws its replacement model.
  // A living crew member's heading as last drawn, and the frame that drew it.
  struct drawn_crew {
    crew_turn turn;
    uint32_t frame{0};
  };
  // Living crew, by where they stand and their own heading, forgotten once undrawn for a while; and the frames drawn.
  std::map<std::array<int32_t, 4>, drawn_crew> crew_turns;
  uint32_t crew_frame{0};
  shadow_mask shadows;

  void set_palette(world::theatre const &theatre, maths::world_position const &position);
  void background(view_parameters const &view, maths::rotation const &rotation);
  // With time-of-day skies, every night sky shows the star bank, and each star takes its own of the space sequence's colours.
  void draw_ground_and_stars(world::theatre const &theatre, camera const &observer, maths::rotation const &rotation, std::span<view_parameters const> views, random_source &random,
                             bool time_of_day = false);
  void draw_model(resources::model_address address, unsigned int octant, maths::rotation const &matrix,
                  view_point const &origin, std::span<view_parameters const> views, glow_rule const &glows = {});
  // Draws a model's shapes, resources::primitive, in order: an original model's painter list or a replacement model's.
  void draw_shapes(auto const &shapes, maths::rotation const &matrix, view_point const &origin,
                   std::span<view_parameters const> views, glow_rule const &glows = {});
  // A world's own buildings and fittings, by both renderers.
  void draw_scenery(resources::world_scenery const &scenery, camera const &observer, maths::rotation const &rotation,
                    std::span<view_parameters const> views);
  // The snow of a world that has it, by both renderers.
  void draw_snow(resources::snowfall const &snow, camera const &observer, maths::rotation const &rotation, std::span<view_parameters const> views);
  void draw_runway(auto const &shapes, maths::rotation const &matrix, view_point const &origin, std::span<view_parameters const> views);
  void draw_figure(figure_shapes const &shapes, maths::rotation const &rotation, view_point const &origin,
                   std::span<view_parameters const> views);
  struct shadow_caster {
    world::placed_object object;
    resources::model_address model;
    std::optional<figure_shapes> figure;                                       // A living person casts their posed figure instead.
    resources::replacement_model const *replacement{nullptr};                  // The model drawn in its place casts instead:
                                                                               // a world's own, or the GPU's replacement.
    bool fixed{false};                                                         // A building or other static object.
  };
  // Where a frame's shadows fall: along the sunlight, onto the raised runways and walkable tops or the ground, each
  // caster's on the highest surface its origin's sunlight reaches, strongest first. None land without sunlight.
  struct shadow_plan {
    struct platform {
      double z;
      double x_min;
      double x_max;
      double y_min;
      double y_max;
    };
    struct landing {
      shadow_caster const *caster;
      std::optional<double> surface;                                           // The platform height it lands on; none for the ground.
      unsigned int coverage;
      std::vector<shadow_step> fade{};                                         // A static shadow's fade along the ground, while the GPU draws.
    };
    view_point sunlight;
    std::vector<platform> platforms;
    std::vector<landing> landings;
  };
  // A landing caster's shadow, cast while its frame is drawn and darkened once the views are: the caster's strength out
  // of 256, its coverage, and its polygons flattened onto the surface, in camera space.
  struct shadow_cast {
    unsigned int strength;
    unsigned int coverage;
    std::vector<std::vector<view_point>> polygons;
  };
  bool dark_sky() const noexcept;
  bool beyond_draw_distance(world::placed_object const &object, camera const &observer) const noexcept;
  shadow_plan plan_shadows(world::theatre const &theatre, camera const &observer, std::span<shadow_caster const> casters, bool fading) const;
  std::vector<shadow_cast> cast_shadows(shadow_plan const &plan, camera const &observer, maths::rotation const &rotation) const;
  // With fragments, records the pixels the shadows would darken there, for the backend to darken them, instead.
  void draw_shadows(std::span<shadow_cast const> casts, std::span<view_parameters const> views, bool full_colour,
                    std::vector<shadow_fragment> *fragments = nullptr);
  std::vector<shadow_fragment> shadow_fragments;                               // The last kept frame's, for the backend.
  bool finishing_on_gpu{false};
  // Where the frame kept on the GPU began: the random stream and the ground's dots, for the CPU to draw it again from.
  random_source kept_random;
  ground_field kept_detail;
  // Puts the random stream and the ground's dots back to where the kept frame began, and falls back to the CPU.
  void lose_kept();
  // A frame from drawing its views to finishing it: what finishing it needs, and its buffers while it waits.
  struct frame_state;
  // A frame whose views the GPU still draws, to be finished next, and one to draw the next frame with. A copy of the
  // renderer, such as a preview, starts with neither.
  struct frame_slots {
    std::unique_ptr<frame_state> waiting;
    std::unique_ptr<frame_state> spare;
    frame_slots() noexcept;
    frame_slots(frame_slots const &) noexcept;
    frame_slots &operator=(frame_slots const &) noexcept;
    ~frame_slots();
  };
  frame_slots slots;
  // The third-person view's rear-view mirror is a picture of its own, drawn by a renderer of its own on the processor,
  // made when first shown; a copy of the renderer has its own copy of it.
  struct mirror_view {
    std::unique_ptr<scene_renderer> renderer;
    mirror_view() noexcept;
    mirror_view(mirror_view const &);
    mirror_view &operator=(mirror_view const &);
    ~mirror_view();
  };
  mirror_view mirror;
  // Draws the mirror's picture for a frame, at a size: what is behind the aircraft, from the pilot's seat.
  void draw_mirror(world::theatre const &theatre, camera const &observer, flight::aircraft_state const &aircraft, unsigned int frame, uint16_t timer,
                   render::video_size size, render::framebuffer &output);
  frame_state &spare_frame();
  // Forgets the frame left drawing, if any, telling the backend it will never be finished.
  void drop_waiting() noexcept;
  // Draws everything of a frame that reads the world, the camera or the random streams, and has the views drawn: by the
  // CPU, by the GPU, or, deferred, begun on the GPU into the frame's own output, or, kept, kept on the GPU, to be
  // finished there. False if the GPU fails to draw it.
  bool draw_frame(world::theatre const &theatre, camera const &observer, unsigned int frame, uint16_t timer, frame_state &state,
                  render::framebuffer &output, instrument_telemetry const *telemetry, bool deferred, bool kept = false);
  // The rest, once the views are drawn: shadows, glow, the gunsight and the cockpit panel, into the output; or, kept, on
  // the GPU, from the shadows' pixels and what the processor draws around and over the views, which the frame's own
  // output keeps, leaving the caller's as it was. False if the GPU fails to finish it.
  bool finish_frame(frame_state &state, render::framebuffer &output);
  // Whether the next frame drawn for this camera would be kept on the GPU and finished there.
  bool keeps(camera const &observer) const noexcept;
  // Swaps the buffers the views were drawn into with the frame's.
  void exchange_buffers(frame_state &state) noexcept;

public:
  scene_renderer(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, render::video_mode video = render::video_mode::ega);
  // Also forgets the fallback settings.
  void configure(scene_settings const &value);
  // What a frame the backend fails to draw is drawn with on the CPU instead, and every frame after it.
  void configure_fallback(scene_settings const &value);
  // Draws with the fallback settings from now on, if there are any: for frames the CPU draws in the backend's place.
  void fall_back();
  // The GPU renderer's backend, or none. It must outlive this renderer and its previews.
  void attach(world_backend *value) noexcept;
  // Whether the next frame's 3D views will be drawn by the attached backend.
  bool gpu_active(camera const &observer) const noexcept;
  void initialise(maths::world_position const &observer, random_source &random);
  indexed_framebuffer const &indexed_frame() const noexcept;
  std::array<render::rgba_pixel, 16> const &colours() const noexcept;
  // The last frame's needles and control marks: on the panel's pixels, or exactly with sharp instruments; none without the panel.
  std::span<instrument_mark const> instrument_marks() const noexcept;
  render_statistics render(world::theatre const &theatre, camera const &observer, unsigned int frame,
                           uint16_t timer, random_source &random, render::framebuffer &output, instrument_telemetry const *telemetry = nullptr);
  // As render, but when the GPU draws the 3D views, nothing waits for it: this frame is left drawing, and the one before
  // it is finished into the output instead, a frame late, or, if none was left drawing, the output is left as it was.
  // Each frame comes out as render draws it. A frame the CPU draws is drawn at once, as render draws it. Render or a
  // change of backend forgets a frame left drawing; a preview leaves it be.
  render_statistics render_deferred(world::theatre const &theatre, camera const &observer, unsigned int frame,
                                    uint16_t timer, random_source &random, render::framebuffer &output, instrument_telemetry const *telemetry = nullptr);
  render_statistics preview(world::theatre const &theatre, camera const &observer, unsigned int frame,
                            uint16_t timer, random_source const &random, render::framebuffer &output, instrument_telemetry const *telemetry = nullptr) const;
  // Whether a backend that can finish frames itself, on the GPU, finishes them there, so that render reads back only the
  // finished frame, and render_kept nothing at all. Off until turned on.
  void finish_on_gpu(bool value) noexcept;
  // As render, but a frame the GPU draws and can finish is kept there, finished, for the caller to show from the GPU or
  // read back with read_kept, and the output is left as it was: true then. A frame drawn at once into the output, as
  // render draws it, gives false.
  bool render_kept(world::theatre const &theatre, camera const &observer, unsigned int frame, uint16_t timer,
                   random_source &random, render::framebuffer &output, instrument_telemetry const *telemetry = nullptr);
  // Reads the last frame kept on the GPU back into the output, as render would have drawn it; false if it can't.
  bool read_kept(render::framebuffer &output);
};

} // namespace corncob::graphics
