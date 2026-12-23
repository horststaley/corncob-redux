#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <set>
#include <string>

// Which of the kept sessions are still to be sent to the receiver, and what its answers mean. Plain C++, so that it is
// checked on Linux and macOS as well; the sending is session_sender.mm's.
namespace corncob::ios::telemetry {

enum class send_result {
  // Safely kept by the receiver: never sent again.
  sent,
  // Not a session the receiver will ever take as it is: not tried again until the app's next start.
  refused,
  // Anything else, such as no answer: tried again later.
  failed,
};

// What an answer's HTTP status says, 0 being no answer.
send_result result_of(int status) noexcept;

class outbox {
private:
  std::filesystem::path folder;
  std::filesystem::path list;
  std::set<std::string> sent;
  std::set<std::string> refused;
  unsigned int failures{0};

  bool save();

public:
  // For the sessions in the folder; the names of those sent are kept in the list, a file of a name to a line.
  outbox(std::filesystem::path sessions_folder, std::filesystem::path sent_list);

  // The oldest session to send, other than the one being recorded, if any: neither sent nor refused, nor empty.
  std::optional<std::filesystem::path> next(std::filesystem::path const &recording) const;
  // Takes the answer to a session, marking it sent if it was, before anything else can be sent.
  send_result answered(std::filesystem::path const &session, int status);
  // How long to wait after a failure: a minute, and twice as long after each one more in a row, up to half an hour.
  std::chrono::seconds wait() const noexcept;
};

} // namespace corncob::ios::telemetry
