// Host reproduction of the on-device model initialisation failure
// (make BACKEND=arcmock run-arc).
//
// The vendor ARC MLI variants of CONV_2D, DEPTHWISE_CONV_2D and FULLY_CONNECTED
// are compiled from the pinned SDK and linked against tests/mock_mli.cc, with
// the earlier model wrapper (birdhouse/bh_model.cc) on top: the code path the
// board executed up to the first MLI library call. It is not the MLI library
// and not the ARC core.
//
// Expected: bring-up does not succeed. On the PC it ends in one of two ways:
//   null store     the interpreter commits a memory plan that still holds a
//                  scratch request no node owns, and writes the planned address
//                  through a pointer that was never set. The arena starts
//                  zeroed, as on the board, so that pointer is null and the PC
//                  traps. The board has memory at address 0 and does not trap.
//   clean failure  AllocateTensors returns an error (status ALLOCATE_TENSORS).
// Bring-up runs in a child process because of the first outcome.
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "firmware/himax_arc/birdhouse/bh_model.h"
#include "firmware/himax_arc/tests/bh_test.h"
#include "firmware/himax_arc/tests/mock_mli.h"
#include "firmware/model/model_constants.h"
#include "firmware/model/student_final_int8_model_data.h"

namespace {

const size_t kArenaBytes = 256 * 1024;

enum Outcome {
  kReady = 70,          // must not happen
  kCleanFailure = 71,   // status ALLOCATE_TENSORS, nothing ready
  kOtherStatus = 72,
  kNullStore = 73,      // SIGSEGV with fault address 0
  kOtherFault = 74,
  kUnclassified = 75,
};

void OnFault(int, siginfo_t* info, void*) {
  _exit(info != nullptr && info->si_addr == nullptr ? kNullStore : kOtherFault);
}

Outcome BringUpInChild() {
  std::fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    struct sigaction action;
    std::memset(&action, 0, sizeof(action));
    action.sa_sigaction = OnFault;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, nullptr);
    sigaction(SIGBUS, &action, nullptr);
    std::vector<uint8_t> arena(kArenaBytes + 16, 0);
    uint8_t* base = arena.data();
    while (reinterpret_cast<uintptr_t>(base) % 16 != 0) ++base;
    const bh::ModelStatus st = bh::ModelInit(birdhouse::g_student_final_int8_model_data,
                                             birdhouse::g_student_final_int8_model_data_len, base,
                                             kArenaBytes);
    if (st == bh::kModelOk) _exit(kReady);
    const bool nothing_ran = !bh::ModelReady() && bh::ModelGetInfo().arena_used == 0 &&
                             bh::ModelInput() == nullptr &&
                             bh::ModelInvoke() == bh::kModelNotReady &&
                             mock_mli::counters().conv2d == 0 &&
                             mock_mli::counters().depthwise == 0 &&
                             mock_mli::counters().fully_connected == 0;
    _exit(st == bh::kModelAllocateTensors && nothing_ran ? kCleanFailure : kOtherStatus);
  }
  int status = 0;
  if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) return kUnclassified;
  const int code = WEXITSTATUS(status);
  return code >= kReady && code <= kOtherFault ? static_cast<Outcome>(code) : kUnclassified;
}

const char* OutcomeName(Outcome outcome) {
  switch (outcome) {
    case kReady: return "READY";
    case kCleanFailure: return "CLEAN_FAILURE_ALLOCATE_TENSORS";
    case kOtherStatus: return "OTHER_STATUS";
    case kNullStore: return "NULL_STORE";
    case kOtherFault: return "OTHER_FAULT";
    case kUnclassified: return "UNCLASSIFIED";
  }
  return "UNKNOWN";
}

}  // namespace

int main() {
  BH_CASE("board kernel variants + earlier wrapper: bring-up fails before any kernel runs");
  const Outcome first = BringUpInChild();
  const Outcome second = BringUpInChild();
  std::printf("  outcome=%s repeat=%s\n", OutcomeName(first), OutcomeName(second));
  BH_CHECK(first != kReady);
  BH_CHECK(first == kNullStore || first == kCleanFailure);
  BH_CHECK(second == first);  // deterministic with a zeroed arena
  std::printf("RESULT {\"outcome\":\"%s\"}\n", OutcomeName(first));
  return bh_test::Finish("arc_backend_earlier_wrapper");
}
