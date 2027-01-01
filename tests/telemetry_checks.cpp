#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include "ports/ios/src/outbox.h"
#include "ports/ios/src/telemetry.h"

namespace {

namespace telemetry = corncob::ios::telemetry;
namespace fs = std::filesystem;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

std::string read(fs::path const &file) {
  std::ifstream in{file, std::ios::binary};
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

void make(fs::path const &file, std::size_t const bytes) {
  std::ofstream{file, std::ios::binary} << std::string(bytes, 'x');
}

fs::path fresh(fs::path const &folder) {
  fs::remove_all(folder);
  fs::create_directories(folder);
  return folder;
}

void token_checks() {
  /// A value is one token of its line, whatever it holds
  require(telemetry::token("") == "-", "an empty value is no token");
  require(telemetry::token("THR + 2=x\n") == "THR_+_2_x_", "a value keeps its spaces, equals signs or line breaks");
  require(telemetry::token("white_sands") == "white_sands", "a plain value changes");
  // An error's message loses what follows its colon, and its paths their folders
  require(telemetry::brief("cannot write save file: /Users/someone/Library/PILOT.SCR.tmp") == "cannot_write_save_file", "an error keeps what follows its colon");
  require(telemetry::brief("no file /var/mobile/Containers/Data/1234/Documents/PILOT.SCR") == "no_file_PILOT.SCR", "an error keeps a path's folders");
  require(telemetry::brief("") == "-", "an empty error is no token");
}

void prune_checks(fs::path const &root) {
  /// The oldest sessions go first, until few enough remain within the space, and nothing else in the folder goes
  auto const folder{fresh(root / "prune")};
  for(int day{10}; day < 35; ++day) make(folder / std::format("session-202612{:02}-120000.log", day), 1000);
  make(folder / "notes.txt", 5000);
  // Named only like the oldest session: not one, so not counted or removed.
  make(folder / "session-20261201-notes.log", 5000);
  make(folder / "session-20261201-120000-02.log", 5000);
  auto const removed{telemetry::prune(folder, 19, 1'000'000)};
  require(removed.size() == 6, std::format("{} sessions were removed rather than 6", removed.size()));
  require(removed.front().filename() == "session-20261210-120000.log" && removed.back().filename() == "session-20261215-120000.log", "not the oldest sessions were removed");
  require(fs::exists(folder / "notes.txt") && fs::exists(folder / "session-20261216-120000.log"), "more than the oldest sessions were removed");
  require(fs::exists(folder / "session-20261201-notes.log") && fs::exists(folder / "session-20261201-120000-02.log"), "a file named like a session was removed");
  // By space: ten of 1,000 bytes in 4,500 leave the newest four.
  // Begun in the same second, the later is the newer, however many there are: -2 before -10.
  make(folder / "session-20261216-120000-2.log", 1000);
  make(folder / "session-20261216-120000-10.log", 1000);
  auto const same_second{telemetry::prune(folder, 19, 1'000'000)};
  require(same_second.size() == 2 && same_second.front().filename() == "session-20261216-120000.log" && same_second.back().filename() == "session-20261216-120000-2.log",
          "sessions begun in one second aren't in the order they began");
  fs::remove(folder / "session-20261216-120000-10.log");
  make(folder / "session-20261216-120000.log", 1000);
  auto const by_space{telemetry::prune(folder, 19, 4500)};
  require(by_space.size() == 15 && fs::exists(folder / "session-20261231-120000.log") && !fs::exists(folder / "session-20261230-120000.log"),
          "the space allowed doesn't keep the newest sessions it holds");
  // A session that can't be removed still takes its space, so newer ones go in its place. Here none can be.
  fs::permissions(folder, fs::perms::owner_read | fs::perms::owner_exec);
  std::error_code refused;
  bool const locked{!fs::remove(folder / "notes.txt", refused) && fs::exists(folder / "notes.txt")};
  auto const none{telemetry::prune(folder, 1, 0)};
  fs::permissions(folder, fs::perms::owner_all);
  require(!locked || (none.empty() && fs::exists(folder / "session-20261231-120000.log")), "sessions that couldn't be removed were said to be");
}

void recorder_checks(fs::path const &root) {
  /// A session is written in lines of a time, a kind and fields; a second's frames are summed, and a slow one is a line
  /// of its own with its scene
  auto const folder{fresh(root / "recorder")};
  for(int day{1}; day <= 20; ++day) make(folder / std::format("session-202611{:02}-120000.log", day), 100);
  fs::path file;
  {
    telemetry::recorder session{folder, std::chrono::system_clock::from_time_t(1'798'000'000)};
    file = session.path();
    require(file.filename() == "session-20261223-042640.log", "the session isn't named for when it began, in UTC: " + file.filename().string());
    session.set_scene("white sands:flying");
    session.line("context", "scene={}", session.scene());
    // On foot, for the reader: as builds before GEN-203 wrote it, and since.
    session.line("walk", "source=tilt roll=-3.4 pitch=0.5 turn=-4.2 look=0.0");
    session.line("walk", "source=tilt roll=0.5 pitch=0.5 turn=0.0 look=0.0 swivel=12.5 swivel_turn=11.0");
    // Since GEN-273, by the lean and by what the device's swing added to it.
    session.line("walk", "source=tilt roll=4.0 pitch=0.5 tilt=12.0 lean=4.0 turn=51.9 look=0.0 swing=-20.0 lean_turn=0.0 swing_turn=48.0 by=tilt");
    // And since GEN-237, by a key while the tilt rests, and with tilt off.
    session.line("walk", "source=tilt roll=8.0 pitch=0.5 turn=18.7 look=0.0 swivel=0.0 swivel_turn=0.0 by=key");
    session.line("walk", "source=none by=key");
    // Since GEN-285, by a finger's drag, with how far.
    session.line("walk", "source=none drag_turn=67.5 drag_look=-10.0 by=drag");
    session.line("walk", "source=tilt roll=4.0 pitch=0.5 tilt=4.0 lean=4.0 turn=14.0 look=0.0 drag_turn=-20.0 drag_look=0.0 by=drag+tilt");
    // Each time the tilt starts or stops turning the pilot, or turns them to the other side.
    session.write("turn", "side=right rate=9.1 lean=3.0 swing=-12.0 peak=0.0");
    session.write("turn", "side=none rate=0.0 lean=0.5 swing=-4.0 peak=51.9");
    // A pause between two turns ends neither the walk nor the count.
    session.line("context", "scene={} page=flight player=walking paused=1", session.scene());
    session.write("turn", "side=left rate=-8.0 lean=-3.1 swing=5.5 peak=0.0");
    session.write("turn", "side=right rate=20.0 lean=6.0 swing=0.0 peak=12.0");
    session.line("pilot", "heading=355.0");
    session.line("pilot", "heading=6.0");
    // Aboard an aircraft and back, which is no turn on foot.
    session.line("context", "scene={}", session.scene());
    session.write("turn", "side=left rate=-9.0 lean=-6.0 swing=0.0 peak=0.0");
    session.line("pilot", "heading=96.0");
    auto const until{std::chrono::steady_clock::now() + std::chrono::milliseconds{1100}};
    while(std::chrono::steady_clock::now() < until) {
      session.frame(1.0 / 60, 0.004, 1.0 / 60);
      std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    // Two frames more, so that however the machine paced the loop there is a second to the flight: if the loop's first
    // second is still open, the first of them closes it and the second begins the next.
    session.frame(1.0 / 60, 0.004, 1.0 / 60);
    session.frame(1.0 / 60, 0.004, 1.0 / 60);
    // A new scene takes none of the last one's frames.
    session.set_scene("menu:menu");
    session.line("touch", "control=item held=0.120 page=menu item=5");
    session.line("scroll", "page=control_setup rows=7");
    // The sliders', as flight_controls.h describes them, for the reader to sum up.
    session.line("controls", "names=throttle,brakes,rudder,gun,item more=");
    session.write("slide", "control=throttle from=160 to=70 held=0.500");
    session.write("slide", "control=throttle from=70 to=20 held=2.000");
    session.write("slide", "control=brakes held=1.250 steer=-0.50");
    session.write("slide", "control=throttle from=20 to=20 held=0.300");
    session.write("slide", "control=rudder left=0.00 right=0.50 held=0.400");
    session.write("slide", "control=rudder left=0.00 right=0.00 held=0.500");
    session.write("slide", "control=stick forward=1.50 back=0.00 left=0.25 right=0.00 held=2.000");
    session.write("slide", "control=stick forward=0.50 back=0.00 left=0.00 right=0.00 held=0.500");
    session.write("slide", "control=drag left=20 right=68 up=0 down=10 held=1.500");
    session.frame(0.080, 0.030, 1.0 / 60);
    session.flush();
    auto const flushed{read(file)};
    require(flushed.find(" context scene=white_sands:flying\n") != std::string::npos, "a flush leaves lines unwritten");
    std::size_t flight_seconds{0};
    for(auto at{flushed.find(" frames n=")}; at != std::string::npos; at = flushed.find(" frames n=", at + 1)) {
      require(flushed.compare(flushed.find('\n', at) - 25, 25, " scene=white_sands:flying") == 0, "a scene's frames were written as another's");
      ++flight_seconds;
    }
    require(flight_seconds == 2, std::format("the flight's frames were written in {} lines rather than its second and the rest", flight_seconds));
  }
  // The new session leaves room: 19 older ones of the 20.
  require(!fs::exists(folder / "session-20261101-120000.log") && fs::exists(folder / "session-20261102-120000.log"), "the oldest session wasn't removed for the new one");
  auto const text{read(file)};
  require(text.starts_with("0.000 session format=1 began=2026-12-23T04:26:40Z\n") || text.starts_with("0.001 session format=1 began=2026-12-23T04:26:40Z\n"),
          "the session doesn't begin with when it began");
  require(text.find(" pruned sessions=1 oldest=session-20261101-120000.log\n") != std::string::npos, "the session doesn't say what was removed");
  require(text.find(" frames n=") != std::string::npos && text.find(" scene=white_sands:flying\n") != std::string::npos, "no second of frames was written");
  require(text.find(" slow ms=80.0 work=30.0 scene=menu:menu\n") != std::string::npos, "the slow frame wasn't written with its scene");
  require(text.find(" dropped=0 work=4.0 work_max=4.0 ms=17:") != std::string::npos, "the frames' line has no dropped frames or milliseconds");
  require(text.ends_with(" end\n"), "the session doesn't end with its end");
}

void limit_checks(fs::path const &root) {
  /// A session stops at its share of the space, and says so
  auto const folder{fresh(root / "limit")};
  fs::path file;
  {
    telemetry::recorder session{folder, std::chrono::system_clock::now()};
    file = session.path();
    std::string const filler(200, 'y');
    for(std::uintmax_t written{0}; written < telemetry::session_bytes + 100'000; written += filler.size()) session.write("filler", filler);
  }
  auto const size{fs::file_size(file)};
  require(size >= telemetry::session_bytes && size < telemetry::session_bytes + 1000, std::format("a session grew to {} bytes", size));
  auto const text{read(file)};
  require(text.find(" limit bytes=") != std::string::npos && !text.ends_with(" end\n"), "a session at its limit doesn't say so, or writes on");
}

void crash_checks(fs::path const &root) {
  /// A crash writes the lines waiting, the signal and a backtrace into the session, and the app still ends by it
  auto const folder{fresh(root / "crash")};
  pid_t const child{fork()};
  require(child >= 0, "no process to crash");
  if(child == 0) {
    telemetry::install_crash_handler();
    auto *const session{new telemetry::recorder{folder, std::chrono::system_clock::now()}};
    telemetry::records(session);
    session->write("before", "crash=soon");
    std::raise(SIGSEGV);
    _exit(0);
  }
  int status{0};
  waitpid(child, &status, 0);
  require(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV, "the crash didn't end the process by its signal");
  auto const sessions{fs::directory_iterator{folder}};
  auto const file{sessions->path()};
  auto const text{read(file)};
  auto const before{text.find(" before crash=soon\n")};
  auto const crash{text.find(" crash signal=SIGSEGV number=11 ")};
  require(before != std::string::npos && crash != std::string::npos && before < crash, "the crash or the line before it is missing:\n" + text);
  require(text.find(" bt n=0 addr=0x") != std::string::npos && text.find(" image=") != std::string::npos, "the crash has no backtrace:\n" + text);
}

void part_checks(fs::path const &root) {
  /// Two parts of a play, as the app writes them around a long absence, for the reader's test to join
  auto const folder{fresh(root / "parts")};
  for(int const part : {1, 2}) {
    telemetry::recorder session{folder, std::chrono::system_clock::from_time_t(1'798'000'000 + part * 60)};
    session.line("play", "first=session-20261223-042740 part={}", part);
    session.set_scene("white_sands:flying");
    session.frame(1.0 / 60, 0.004, 1.0 / 60);
    // A turn on foot to one side before the absence and to the other after it, which the times alone put close together.
    session.line("context", "scene={} page=flight player=walking", session.scene());
    if(part == 1) session.line("walk", "source=tilt roll=3.0 pitch=0.5 tilt=6.0 lean=3.0 turn=9.1 look=0.0 swing=0.0 lean_turn=0.0 swing_turn=9.1 by=tilt");
    session.write("turn", part == 1 ? "side=right rate=9.1 lean=3.0 swing=0.0 peak=0.0" : "side=left rate=-9.0 lean=-3.0 swing=0.0 peak=0.0");
    session.write("turn", "side=none rate=0.0 lean=0.5 swing=0.0 peak=20.0");
    if(part == 1) session.line("left", "part={}", part);
  }
  require(fs::exists(folder / "session-20261223-042740.log") && fs::exists(folder / "session-20261223-042840.log"), "the play's parts aren't there");
}

void outbox_checks(fs::path const &root) {
  /// Each finished session is to be sent until the receiver has it, oldest first, and never again after
  auto const folder{fresh(root / "outbox")};
  auto const list{folder / "sent-sessions"};
  auto const session{[&](std::string const &name){return folder / ("session-20261223-" + name + ".log");}};
  make(session("120000-10"), 10);
  make(session("120000-2"), 10);
  make(session("110000"), 10);
  make(session("100000"), 0);
  make(session("130000"), 10);
  make(folder / "notes.log", 10);
  using telemetry::send_result;
  {
    telemetry::outbox outbox{folder, list};
    require(outbox.next() == session("110000"), "an empty session or a newer one is to be sent first");
    // A failure leaves it the next to send, after a wait that grows to half an hour.
    int waited{0};
    for(int const minutes : {1, 2, 4, 8, 16, 30, 30, 30}) {
      require(outbox.answered(session("110000"), ++waited % 2 == 0 ? 0 : 503) == send_result::failed, "no answer, or an error's, is no failure");
      require(outbox.wait() == std::chrono::minutes{minutes}, std::format("the wait after {} failures isn't {} minutes", waited, minutes));
    }
    require(outbox.next() == session("110000"), "a session that failed isn't to be sent again");
    require(outbox.answered(session("110000"), 200) == send_result::sent && outbox.next() == session("120000-2"), "a session sent is to be sent again");
    outbox.answered(session("120000-2"), 502);
    require(outbox.wait() == std::chrono::minutes{1}, "a session sent doesn't end the row of failures");
    // One the receiver won't take doesn't hold up the rest.
    require(outbox.answered(session("120000-2"), 413) == send_result::refused && outbox.next() == session("120000-10"), "a refused session holds up the rest");
    outbox.answered(session("120000-10"), 200);
    outbox.answered(session("130000"), 200);
    fs::path recording;
    {
      telemetry::recorder recorder{folder, std::chrono::system_clock::from_time_t(1'798'000'000)};
      recorder.flush();
      recording = recorder.path();
      require(telemetry::being_recorded(recording) && !outbox.next(), "the session being recorded is to be sent");
      // Another begun in the same second is another file, and the first stays open.
      telemetry::recorder const second{folder, std::chrono::system_clock::from_time_t(1'798'000'000)};
      require(second.path() != recording && telemetry::being_recorded(second.path()) && telemetry::being_recorded(recording), "two recorders share a file");
    }
    require(!telemetry::being_recorded(recording) && outbox.next() == recording, "a session isn't to be sent once it has ended");
    for(auto const &ended : telemetry::sessions(folder)) {
      if(ended.file.filename().string().starts_with("session-20261223-0")) fs::remove(ended.file);
    }
  }
  {
    // The app starts again: what was sent stays sent, and what was refused gets another try.
    telemetry::outbox outbox{folder, list};
    require(outbox.next() == session("120000-2"), "a start forgets what was sent, or never tries a refused session again");
    fs::remove(session("110000"));
    outbox.answered(session("120000-2"), 200);
    require(read(list) == "session-20261223-120000-10.log\nsession-20261223-120000-2.log\nsession-20261223-130000.log\n", "the list isn't of the sessions sent and still kept: " + read(list));
  }
  {
    // Where the list can't be written, this run still sends each once.
    telemetry::outbox outbox{folder, folder / "missing" / "sent-sessions"};
    outbox.answered(session("120000-2"), 200);
    require(outbox.next() == session("120000-10"), "a session is to be sent twice where the list can't be written");
  }
  for(int const status : {0, 100, 201, 204, 302, 401, 403, 404, 408, 429, 500, 502, 503, 507}) {
    require(telemetry::result_of(status) == send_result::failed, std::format("{} isn't tried again later", status));
  }
  require(!telemetry::outbox{root / "nowhere", list}.next(), "there is a session to send in no folder");
}

void cost_checks(fs::path const &root) {
  /// What the recorder costs a frame, at the most: here every frame writes what the app writes only once a second, a
  /// frames line with its histogram, the stick and the aircraft, so the real cost is less
  auto const folder{fresh(root / "cost")};
  telemetry::recorder session{folder, std::chrono::system_clock::now()};
  int constexpr frames{6000};
  auto const began{std::chrono::steady_clock::now()};
  for(int frame{0}; frame < frames; ++frame) {
    session.set_scene(frame % 2 == 0 ? "white_sands:flying:cockpit:cpu" : "white_sands:flying:chase:cpu");
    session.frame(0.0167 + (frame % 7) * 0.0003, 0.012, 1.0 / 60);
    session.line("stick", "source={} x={} y={}", "tilt", frame % 128, -40);
    session.line("flight", "speed={:.0f} alt={:.0f} heading={:.0f} pitch={:.1f} roll={:.1f} throttle={} flaps={:d} ground={:d} stalled={:d} autopilot={:d} brakes={:d} rudder={}",
                 212.0, 3400.0, 271.0, -3.5, 12.25, 150, 0, false, false, false, false, -512);
  }
  double const each{std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() / frames};
  std::cout << std::format("the recorder takes at most {:.1f} us a frame, {:.3f}% of a 60 Hz frame", each * 1e6, each * 60 * 100) << std::endl;
  // Far above what it takes, so that a busy machine doesn't fail it: a tenth of a frame would show in frame times.
  require(each < 0.1 / 60, std::format("the recorder takes {:.1f} us a frame", each * 1e6));
}

} // anonymous namespace

int main(int const argc, char **const argv) {
  /// The iPhone's play sessions, written as the app writes them
  try {
    require(argc == 2, "usage: telemetry_checks FOLDER");
    fs::path const root{argv[1]};
    token_checks();
    prune_checks(root);
    recorder_checks(root);
    limit_checks(root);
    crash_checks(root);
    part_checks(root);
    outbox_checks(root);
    cost_checks(root);
  } catch(std::exception const &error) {
    std::cerr << "FAILED: " << error.what() << std::endl;
    return EXIT_FAILURE;
  }
  std::cout << "sessions are written, limited, pruned, keep their crashes and are sent once" << std::endl;
  return EXIT_SUCCESS;
}
