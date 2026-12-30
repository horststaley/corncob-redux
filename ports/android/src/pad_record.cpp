#include "pad_record.h"

namespace corncob::android {

namespace {

void play_on(pad_canvas &canvas, pad_record::a_box const &box) {
  canvas.box(box.at, box.corner, box.fill, box.edge, box.edge_width);
}

void play_on(pad_canvas &canvas, pad_record::some_words const &words) {
  canvas.words(words.text, words.at, words.size, words.least, words.colour, words.even);
}

void play_on(pad_canvas &canvas, pad_record::a_shape const &shape) {
  canvas.shape(shape.steps, shape.colour, shape.line_width);
}

} // anonymous namespace

void pad_record::play(pad_canvas &canvas) const {
  for(auto const &each : drawn) std::visit([&](auto const &what){play_on(canvas, what);}, each);
}

} // namespace corncob::android
