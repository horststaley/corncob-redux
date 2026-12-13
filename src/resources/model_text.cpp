#include "model_text.h"
#include <algorithm>
#include <charconv>
#include <format>
#include <limits>

namespace corncob::resources::model_text {

std::vector<std::string_view> words(std::string_view line) {
  line = line.substr(0, line.find('#'));
  std::vector<std::string_view> result;
  while(!line.empty()) {
    auto const start{line.find_first_not_of(" \t\r")};
    if(start == std::string_view::npos) break;
    line.remove_prefix(start);
    auto const end{std::min(line.find_first_of(" \t\r"), line.size())};
    result.push_back(line.substr(0, end));
    line.remove_prefix(end);
  }
  return result;
}

std::optional<int64_t> number(std::string_view word) {
  int base{10};
  bool negative{false};
  if(word.starts_with('-')) {
    negative = true;
    word.remove_prefix(1);
  }
  if(word.starts_with("0x") || word.starts_with("0X")) {
    base = 16;
    word.remove_prefix(2);
  }
  if(word.empty()) return std::nullopt;
  uint32_t value{0};
  auto const [end, error]{std::from_chars(word.data(), word.data() + word.size(), value, base)};
  if(error != std::errc{} || end != word.data() + word.size()) return std::nullopt;
  return negative ? -static_cast<int64_t>(value) : static_cast<int64_t>(value);
}

std::invalid_argument statement::fail(std::string_view const problem) const {
  return std::invalid_argument{std::format("{} line {}: {}", source, line, problem)};
}

int64_t statement::value(size_t const index, int64_t const minimum, int64_t const maximum, std::string_view const what) const {
  auto const parsed{number(words[index])};
  if(!parsed || *parsed < minimum || *parsed > maximum) throw fail(std::format("{} must be a whole number from {} to {}", what, minimum, maximum));
  return *parsed;
}

void for_each_statement(std::string_view const text, std::string_view const source, std::string_view const kind,
                        std::string_view const header, std::function_ref<void(statement const &)> const read) {
  /// One statement to a line, numbered from 1, blank lines and comments counted but skipped
  bool started{false};
  unsigned int line_number{0};
  size_t position{0};
  while(position <= text.size()) {
    auto const end{std::min(text.find('\n', position), text.size())};
    auto const line{words(text.substr(position, end - position))};
    position = end + 1;
    ++line_number;
    if(line.empty()) continue;
    statement const current{
      .words{line},
      .source{source},
      .line{line_number},
    };
    if(started) {
      read(current);
    } else if(line.front() != header || line.size() != 2 || line[1] != "1") {
      throw current.fail(std::format("{} starts with \"{} 1\"", kind, header));
    } else {
      started = true;
    }
  }
  if(!started) throw std::invalid_argument{std::format("{} is empty", source)};
}

bool is_shape(std::string_view const keyword) {
  return keyword == "polygon" || keyword == "line" || keyword == "point" || keyword == "disc";
}

bool read_shape(statement const &line, std::vector<primitive> &shapes) {
  /// The shapes common to every model the fork describes in text, drawn in the order they are written
  auto const keyword{line.words.front()};
  if(!is_shape(keyword)) return false;
  if(line.words.size() < 2) throw line.fail("a shape needs a colour");
  auto const parsed{number(line.words[1])};
  if(!parsed || *parsed < 0 || *parsed > std::numeric_limits<colour_reference>::max()) throw line.fail("a colour is 0 to 255, or an original colour variable from 0x100 to 0xffff");
  auto const shade{static_cast<colour_reference>(*parsed)};
  // corners from word `first` on, three numbers each
  auto corners{[&](size_t const first, size_t const minimum){
    if(line.words.size() < first || (line.words.size() - first) % 3 != 0) throw line.fail("corners take three numbers each, x y z");
    if((line.words.size() - first) / 3 < minimum) throw line.fail(std::format("{} needs at least {} corners", keyword, minimum));
    std::vector<maths::fixed_vector> points;
    for(size_t i{first}; i != line.words.size(); i += 3) {
      auto coordinate{[&](size_t const index){
        return static_cast<int16_t>(line.value(index, std::numeric_limits<int16_t>::min(), std::numeric_limits<int16_t>::max(), "a coordinate"));
      }};
      points.push_back({coordinate(i), coordinate(i + 1), coordinate(i + 2)});
    }
    return points;
  }};
  if(keyword == "polygon") {
    shapes.emplace_back(polygon{
      .vertices{corners(2, 3)},
      .colour{shade},
    });
  } else if(keyword == "line") {
    shapes.emplace_back(wireframe{.lines{polyline{
      .vertices{corners(2, 2)},
      .colour{shade},
    }}});
  } else if(keyword == "point") {
    if(line.words.size() != 5) throw line.fail("point takes a colour and one corner, x y z");
    shapes.emplace_back(point_cloud{.points{coloured_point{
      .position{maths::fixed_vector{corners(2, 1).front()}},
      .colour{shade},
    }}});
  } else {
    if(line.words.size() != 6) throw line.fail("disc takes a colour, a diameter and its centre, x y z");
    auto const diameter{static_cast<uint16_t>(line.value(2, 1, std::numeric_limits<uint16_t>::max(), "a diameter"))};
    shapes.emplace_back(disc_cloud{.discs{coloured_disc{
      .position{maths::fixed_vector{corners(3, 1).front()}},
      .diameter{diameter},
      .colour{shade},
    }}});
  }
  return true;
}

} // namespace corncob::resources::model_text
