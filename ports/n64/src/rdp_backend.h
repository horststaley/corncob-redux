// The N64's graphics chips drawing the game's frames: the 3D views from the renderer's recording, the cockpit panel and
// the gunsight, through libdragon's rdpq, the RSP setting up each triangle and the RDP filling it.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>
#include <rspq.h>
#include <surface.h>
#include "graphics/world_backend.h"

namespace corncob::n64 {

// Draws each frame the renderer keeps into the surface attached with rdpq_attach, with this Z-buffer, and finishes it
// there: the caller shows it with rdpq_detach_show. The original look alone, in the palette's colours; a frame asking for
// anything else, or for the processor's copy of what it drew, fails, and the renderer draws it, and the rest, on the CPU.
class rdp_backend final : public graphics::world_backend {
public:
  // Frames whose memory the RDP may still be reading at once: the display's buffers, and one more being drawn.
  static unsigned int constexpr frames_in_flight{4};

  explicit rdp_backend(surface_t &depth);
  // The polygons of the last frame kept, as the renderer counts them.
  unsigned int polygons() const noexcept {return polygon_count;}
  // Waits until the RSP has read the model corners of every frame kept so far, which the next frame's scene moves
  // (animated models) or lets go (posed models).
  void settle() const {rspq_syncpoint_wait(corners_read);}

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override;
  bool finishes() const noexcept override {return true;}
  bool draws_cockpit() const noexcept override {return true;}
  void keep(graphics::world_frame const &frame, graphics::view_drawing const &drawing) override;
  void complete(graphics::frame_finish const &finish) override;
  void hand_back(render::framebuffer &output) override;

private:
  // complete's work: the views' surroundings, the panel and the gunsight.
  void finish_frame(graphics::frame_finish const &finish);
  // Where the panel goes on the frame: the frame's pixels it covers, and which of the panel's pixels each takes.
  struct panel_layout {
    std::shared_ptr<graphics::indexed_framebuffer const> base;                 // The panel without its instruments.
    double left{0};
    double top{0};
    double scale{0};
    graphics::clip_rectangle covered{};
    unsigned int stride{0};
    std::vector<unsigned int> columns;                                         // The panel's column for each column covered,
    std::vector<unsigned int> rows;                                            // and its row for each row.
    // For each of the panel's columns, and each of its rows, the first column (or row) covered that takes it, and the
    // first after, which take the next; as many as take none.
    std::vector<unsigned int> column_starts;
    std::vector<unsigned int> row_starts;

    bool same(graphics::cockpit_finish const &cockpit, graphics::clip_rectangle const &area) const noexcept;
  };
  // What the RDP reads from memory after the CPU has moved on, kept until it may have.
  struct frame_memory {
    std::vector<uint8_t> panel;                                                // The panel's pixels as the frame shows them, in its indices.
    alignas(16) std::array<uint16_t, 16> colours{};                            // Each index as shown, 16 bits a pixel.
    // What the panel was made from: the layout's base but for these blocks, drawn over, when it was made for the layout.
    std::shared_ptr<graphics::indexed_framebuffer const> base;
    graphics::drawn_rows drawn;
  };

  surface_t &depth;
  std::array<frame_memory, frames_in_flight> memory;
  unsigned int slot{0};
  panel_layout layout;
  std::vector<graphics::clip_rectangle> views;                                 // The last frame's views' bounds.
  unsigned int polygon_count{0};
  rspq_syncpoint_t corners_read{0};                                            // Reached once the RSP has read the last frame's.
};

} // namespace corncob::n64
