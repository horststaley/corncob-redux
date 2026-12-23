#include "outbox.h"
#include <algorithm>
#include <fstream>
#include <utility>
#include "telemetry.h"

namespace corncob::ios::telemetry {

send_result result_of(int const status) noexcept {
  switch(status) {
  case 200:
    return send_result::sent;
  case 400:                                                                    // Not a session's name, or not a session.
  case 409:                                                                    // Another session is kept under its name.
  case 411:                                                                    // No length given.
  case 413:                                                                    // Too large.
    return send_result::refused;
  default:
    return send_result::failed;
  }
}

outbox::outbox(std::filesystem::path sessions_folder, std::filesystem::path sent_list) :
  folder{std::move(sessions_folder)},
  list{std::move(sent_list)} {
  std::ifstream in{list};
  for(std::string name; std::getline(in, name);) {
    if(!name.empty()) sent.insert(name);
  }
}

std::optional<std::filesystem::path> outbox::next(std::filesystem::path const &recording) const {
  for(auto const &session : sessions(folder)) {
    auto const name{session.file.filename().string()};
    if(session.bytes == 0 || name == recording.filename().string() || sent.contains(name) || refused.contains(name)) continue;
    return session.file;
  }
  return std::nullopt;
}

send_result outbox::answered(std::filesystem::path const &session, int const status) {
  auto const result{result_of(status)};
  auto const name{session.filename().string()};
  switch(result) {
  case send_result::sent:
    failures = 0;
    sent.insert(name);
    // A list that can't be written still holds for this run; the receiver takes a session sent twice once.
    save();
    break;
  case send_result::refused:
    refused.insert(name);
    break;
  case send_result::failed:
    ++failures;
    break;
  }
  return result;
}

std::chrono::seconds outbox::wait() const noexcept {
  std::chrono::seconds constexpr most{std::chrono::minutes{30}};
  std::chrono::seconds const doubled{std::chrono::minutes{1 << std::clamp(static_cast<int>(failures) - 1, 0, 5)}};
  return std::min(doubled, most);
}

bool outbox::save() {
  // Sessions deleted since need no mark.
  std::erase_if(sent, [&](std::string const &name){
    std::error_code error;
    return std::filesystem::status(folder / name, error).type() == std::filesystem::file_type::not_found;
  });
  // Written whole beside the list, then put in its place, so that being killed leaves the old list or the new.
  auto partial{list};
  partial += ".partial";
  {
    std::ofstream out{partial, std::ios::trunc};
    for(auto const &name : sent) out << name << '\n';
    out.close();
    if(!out) return false;
  }
  std::error_code error;
  std::filesystem::rename(partial, list, error);
  return !error;
}

} // namespace corncob::ios::telemetry
