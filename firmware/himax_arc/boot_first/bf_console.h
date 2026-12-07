// Command dispatcher of the boot-first application.
//
// Wire contract (host to device): printable ASCII, a line ends with CR, LF is
// ignored, at most kLineMax characters, no echo, no prompt. A line with a
// receive error, a non-printable byte or too many characters is rejected as a
// whole. Replies are CR LF terminated lines that start with "BIRDHOUSE ".
//
// Capture gate: identity query answered -> AT+BIRDDMA=1 -> AT+BIRDRUN=1, once
// per boot. The PDM block is initialised only inside the accepted BIRDRUN.
#ifndef BIRDHOUSE_HIMAX_BF_CONSOLE_H_
#define BIRDHOUSE_HIMAX_BF_CONSOLE_H_

#include <cstdint>

namespace bf {

constexpr uint32_t kLineMax = 64;
constexpr uint64_t kMarkerPeriodUs = 2000000;
constexpr char kFrozenModelSha256[] =
    "9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55";

struct Gate {
  bool identity_served;
  bool armed;
  bool run_attempted;
};

// LED meaning, independent of the serial link. Value + 1 is the number of
// blips per two seconds for the four idle states.
enum Optical {
  kOptIdle = 0,      // 1 blip: running, no identity request yet
  kOptIdentity = 1,  // 2 blips: identity request received and answered
  kOptArmed = 2,     // 3 blips: shutdown observation armed
  kOptDone = 3,      // 4 blips: the one capture attempt of this boot is over
  kOptCapture = 4,   // steady on
  kOptTxFault = 5,   // fast blinking
};

// Receives, and executes at most one complete line.
void ConsolePoll();
// Repeats the unsolicited boot line until the first complete line arrives.
void ConsoleMarker(uint64_t now_us);
const Gate& ConsoleGate();
Optical ConsoleOptical();
bool LedOn(Optical state, uint32_t milliseconds);

#if defined(BIRDHOUSE_HOST_BUILD)
void ConsoleTestReset();
#endif

}  // namespace bf

#endif  // BIRDHOUSE_HIMAX_BF_CONSOLE_H_
