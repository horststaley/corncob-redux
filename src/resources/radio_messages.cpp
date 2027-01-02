#include "radio_messages.h"
#include <array>
#include <stdexcept>
#include <utility>
#include "resources/assets.h"
#include "resources/binary_reader.h"

namespace corncob::resources {

#ifndef N64
namespace {

// The errands' messages: a title, and what is under it.
std::vector<std::string> errand_words(radio_notice const notice) {
  switch(notice) {
  case radio_notice::lost_presents:
    return {"                 Lost Presents", "", "  Eight presents are somewhere in the mall, each with", "  three balloons. Walk up to one to pick it up: the",
            "  screen points to the nearest. Then take them all to", "  the big tree. Nothing will bother you."};
  case radio_notice::parked_saucer:
    return {"                 Parked Saucer", "", "  The screen points to the empty saucer. Stand by it,", "  plant your charge, get clear, and set it off.",
            "  Plant: ", "  Set off: "};
  case radio_notice::presents_home:
    return {"           Every present is back!", "", "  All eight are under the big tree again, just in time", "  for Christmas. Well done!", "",
            "  Stay and look round for as long as you like."};
  case radio_notice::saucer_burst:
    return {"            That saucer won't be back!", "", "  The car park is clear, nobody was anywhere near, and", "  the saucers up there slept right through it.",
            "  Well done! Stay and look round for as long as you", "  like."};
  case radio_notice::errand_over:
    return {"            You have done that one!", "", "  It is won, and stays won. Another theater, opened", "  new, has it to do again."};
  default:
    return {};
  }
}

} // anonymous namespace
#endif

radio_message read_radio_message(radio_notice const notice) {
  /// Decode original BLACKBOX records directly, preserving their byte-column boxes, BIOS cursor positions and complete text
  if(notice == radio_notice::saucers_awake) {
    // laid out as the original's news of an objective is
    return {
      .border{.left{72}, .top{48}, .width{480}, .height{108}},
      .background{.left{80}, .top{54}, .width{464}, .height{96}},
      .lines{
        {11, 5, "                The saucers are awake!"},
        {11, 7, "  You hit one, so none of them is dozing now. They fly,"},
        {11, 8, "  and send homing KLAs after you. Shoot down every one"},
        {11, 9, "  that is left, and the presents are safe."},
      },
    };
  }
#ifndef N64
  if(auto const words{errand_words(notice)}; !words.empty()) {
    // as the news of an objective is laid out, its box a line higher
    radio_message result{
      .border{.left{72}, .top{48}, .width{480}, .height{122}},
      .background{.left{80}, .top{54}, .width{464}, .height{110}},
      .lines{},
    };
    for(auto const &line : words) result.lines.push_back({.column{11}, .row{5 + static_cast<int>(result.lines.size())}, .text{line}});
    return result;
  }
#endif
  std::array<unsigned int, std::to_underlying(radio_notice::saucers_awake)> constexpr addresses{
    0x0f83, 0x0fdc, 0x102f, 0x1127, 0x1249, 0x129f, 0x12ed, 0x14ae, 0x15f8, 0x174d, 0x189d,
  };
  auto const source{engine_data_asset()};
  binary_reader const data{source};
  unsigned int offset{addresses.at(std::to_underlying(notice))};
  auto box{[&]{
    message_box const result{
      .left{data.word(offset) * 8},
      .top{data.word(offset + 2)},
      .width{data.word(offset + 4) * 8},
      .height{data.word(offset + 6)},
    };
    offset += 8;
    return result;
  }};
  radio_message result{
    .border{box()},
    .background{box()},
    .lines{},
  };
  while(data.byte(offset) != 255) {
    message_line line{
      .column{data.byte(offset)},
      .row{data.byte(offset + 1)},
      .text{},
    };
    offset += 2;
    while(data.byte(offset) != 0) {
      if(line.text.size() >= 80) throw std::invalid_argument{"original radio message exceeds its BIOS line width"};
      line.text += static_cast<char>(data.byte(offset++));
    }
    ++offset;
    result.lines.push_back(std::move(line));
    if(result.lines.size() > 25) throw std::invalid_argument{"original radio message has too many lines"};
  }
  return result;
}

} // namespace corncob::resources
