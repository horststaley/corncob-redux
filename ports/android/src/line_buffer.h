#pragma once

#include <functional>
#include <streambuf>
#include <string>
#include <unordered_map>
#include <utility>

namespace corncob::android {

// For a stream that several threads write to, piece by piece: hands on each thread's lines whole, as each ends, however the
// others' pieces fall between its own. It must outlast every write, and what it hands lines to may be called by any thread.
class line_buffer final : public std::streambuf {
private:
  std::function<void(std::string const &)> take;

  // The calling thread's line, as far as it has come.
  std::string &line() const {
    thread_local std::unordered_map<line_buffer const *, std::string> lines;
    return lines[this];
  }
  void add(std::string &line, char const each) const {
    if(each != '\n') {
      line += each;
      return;
    }
    take(line);
    line.clear();
  }

protected:
  int_type overflow(int_type const each) override {
    if(!traits_type::eq_int_type(each, traits_type::eof())) add(line(), traits_type::to_char_type(each));
    return traits_type::not_eof(each);
  }
  std::streamsize xsputn(char const *const text, std::streamsize const count) override {
    std::string &mine{line()};
    for(std::streamsize at{0}; at < count; ++at) add(mine, text[at]);
    return count;
  }

public:
  explicit line_buffer(std::function<void(std::string const &)> take) : take{std::move(take)} {}
};

} // namespace corncob::android
