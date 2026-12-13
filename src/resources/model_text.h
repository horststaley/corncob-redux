#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>
#include "resources/geometry_bank.h"

// The text that describes the fork's own models: docs/replacement-models.md is its reference.
namespace corncob::resources::model_text {

// One line's words, without its comment.
std::vector<std::string_view> words(std::string_view line);
// A whole number in decimal, or in hexadecimal after 0x.
std::optional<int64_t> number(std::string_view word);

// One line of a model's text, numbered from 1, to read and to name in what is wrong with it.
struct statement {
  std::span<std::string_view const> words;
  std::string_view source;                                                     // what the text is, such as "replacement model"
  unsigned int line;

  std::invalid_argument fail(std::string_view problem) const;
  // Word `index` as a whole number from `minimum` to `maximum`; `what` names it if it is not one.
  int64_t value(size_t index, int64_t minimum, int64_t maximum, std::string_view what) const;
};

// Hands `read` each statement of `text` after its first, which must be "`header` 1"; `kind` names what the text starts, such
// as "a model". Text with no statements at all is refused as empty.
void for_each_statement(std::string_view text, std::string_view source, std::string_view kind, std::string_view header,
                        std::function_ref<void(statement const &)> read);

// Whether a statement's first word starts a polygon, line, point or disc.
bool is_shape(std::string_view keyword);
// Reads a polygon, line, point or disc statement onto `shapes`; false, leaving them as they were, for any other statement.
bool read_shape(statement const &line, std::vector<primitive> &shapes);

} // namespace corncob::resources::model_text
