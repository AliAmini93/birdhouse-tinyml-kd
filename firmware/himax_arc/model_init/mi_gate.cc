#include "firmware/himax_arc/model_init/mi_gate.h"

#include <type_traits>

#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/himax_arc/birdhouse/bh_runtime.h"
#include "firmware/himax_arc/birdhouse/bh_selftest_expected.h"
#include "firmware/himax_arc/boot_first/bf_console.h"
#include "firmware/himax_arc/boot_first/bf_pdm_guard.h"
#include "firmware/himax_arc/boot_first/bf_transport.h"
#include "firmware/himax_arc/model_init/mi_model.h"

// Link names of the interposed functions. `ld --wrap=S` sends every reference
// to S from another object to __wrap_S and resolves __real_S to S itself. If a
// name below were wrong the link would fail on the unresolved __real_ symbol.
#define MI_SYM_SELFTEST_ALL "_ZN2bh23RuntimeSelfTestModelAllEv"
#define MI_SYM_SELFTEST_STEP "_ZN2bh20RuntimeSelfTestModelEi"
#define MI_SYM_PRINT_INFO "_ZN2bh16RuntimePrintInfoEv"
#if defined(BIRDHOUSE_HOST_BUILD)
static_assert(std::is_same<uint32_t, unsigned int>::value, "link name of bf::LedOn");
#define MI_SYM_LED_ON "_ZN2bf5LedOnENS_7OpticalEj"
#else
static_assert(std::is_same<uint32_t, unsigned long>::value, "link name of bf::LedOn");
#define MI_SYM_LED_ON "_ZN2bf5LedOnENS_7OpticalEm"
#endif

namespace bh {
namespace mi {

int WrapSelfTestAll() __asm__("__wrap_" MI_SYM_SELFTEST_ALL);
int RealSelfTestAll() __asm__("__real_" MI_SYM_SELFTEST_ALL);
int WrapSelfTestStep(int step) __asm__("__wrap_" MI_SYM_SELFTEST_STEP);
int RealSelfTestStep(int step) __asm__("__real_" MI_SYM_SELFTEST_STEP);
void WrapPrintInfo() __asm__("__wrap_" MI_SYM_PRINT_INFO);
void RealPrintInfo() __asm__("__real_" MI_SYM_PRINT_INFO);
bool WrapLedOn(bf::Optical state, uint32_t milliseconds) __asm__("__wrap_" MI_SYM_LED_ON);
bool RealLedOn(bf::Optical state, uint32_t milliseconds) __asm__("__real_" MI_SYM_LED_ON);

namespace {

bool g_passed = false;  // one complete sequence without a mismatch, this boot

// The model runs only after the build was identified over a working link, and
// never again once it is locked.
bool Permitted() {
  const char* refused = nullptr;
  if (bf::TxFaulted()) {
    refused = "tx_fault";  // nothing can be reported; nothing is started
  } else if (!bf::ConsoleGate().identity_served) {
    refused = "identity_required";
  } else if (ModelLocked()) {
    refused = "model_locked";
  }
  if (refused == nullptr) return true;
  bh_port_printf("BIRDHOUSE GATE refused=%s\n", refused);
  if (ModelLocked()) ModelDiagPrint();
  return false;
}

unsigned long ElapsedMs(uint64_t since_us) {
  const uint64_t now = bh_port_now_us();
  const uint64_t ms = now >= since_us ? (now - since_us) / 1000u : 0u;
  return ms > 0xFFFFFFFFu ? 0xFFFFFFFFul : static_cast<unsigned long>(ms);
}

void Report(const char* verdict, int steps, int worst, uint64_t since_us) {
  const Diag& d = ModelDiag();
  const bf::Gate& gate = bf::ConsoleGate();
  const bf::PdmReport& pdm = bf::PdmGetReport();
  bh_port_printf(
      "BIRDHOUSE MODELTEST verdict=%s steps=%d max_abs_diff=%d tolerance=%d elapsed_ms=%lu "
      "stage=%s locked=%d ready=%d invokes=%lu armed=%d run_attempted=%d pdm=%s "
      "pdm_open_calls=%lu\n",
      verdict, steps, worst, kSelfTestTolerance, ElapsedMs(since_us), StageName(d.stage),
      d.locked ? 1 : 0, ModelReady() ? 1 : 0, d.invokes_ok, gate.armed ? 1 : 0,
      gate.run_attempted ? 1 : 0, bf::PdmStatusName(pdm.status),
      static_cast<unsigned long>(pdm.open_calls));
}

}  // namespace

int WrapSelfTestAll() {
  if (!Permitted()) return -1;
  const uint64_t t0 = bh_port_now_us();
  const int worst = RealSelfTestAll();
  if (worst < 0) {
    // Bring-up or Invoke failed (the model is locked and said why), or the
    // runtime was busy.
    Report(ModelLocked() ? "LOCKED" : "NOT_RUN", 0, kUnknown, t0);
    return worst;
  }
  if (worst > kSelfTestTolerance) {
    ModelLockSelfTest(kUnknown, worst);
    Report("LOCKED", kSelfTestSteps, worst, t0);
    return worst;
  }
  g_passed = true;
  Report("PASS", kSelfTestSteps, worst, t0);
  return worst;
}

int WrapSelfTestStep(int step) {
  if (!Permitted()) return -1;
  const uint64_t t0 = bh_port_now_us();
  const int diff = RealSelfTestStep(step);
  if (diff < 0) {
    Report(ModelLocked() ? "LOCKED" : "NOT_RUN", 0, kUnknown, t0);
    return diff;
  }
  if (diff > kSelfTestTolerance) {
    ModelLockSelfTest(step, diff);
    Report("LOCKED", 1, diff, t0);
    return diff;
  }
  Report("STEP_OK", 1, diff, t0);  // a single step is not the pass verdict
  return diff;
}

// Inside the identity reply. Reads state only.
void WrapPrintInfo() {
  RealPrintInfo();
  const Diag& d = ModelDiag();
  bh_port_printf(
      "BIRDHOUSE INFO guard=model-init kernels=reference stage=%s locked=%d selftest=%s "
      "invokes_ok=%lu\n",
      StageName(d.stage), d.locked ? 1 : 0, TestVerdictName(GateVerdict()), d.invokes_ok);
}

bool WrapLedOn(bf::Optical state, uint32_t milliseconds) {
  if (state == bf::kOptTxFault || state == bf::kOptCapture) return RealLedOn(state, milliseconds);
  if (ModelLocked()) return milliseconds % 2000 < 1000;
  if (g_passed && (state == bf::kOptIdle || state == bf::kOptIdentity)) {
    const uint32_t t = milliseconds % 2000;
    return t / 240 < 5 && t % 240 < 80;
  }
  return RealLedOn(state, milliseconds);
}

TestVerdict GateVerdict() {
  if (ModelLocked()) return kTestLocked;
  return g_passed ? kTestPass : kTestNotRun;
}

const char* TestVerdictName(TestVerdict verdict) {
  switch (verdict) {
    case kTestNotRun: return "NOT_RUN";
    case kTestPass: return "PASS";
    case kTestLocked: return "LOCKED";
  }
  return "UNKNOWN";
}

bool GateLedOn(int optical_state, uint32_t milliseconds) {
  return WrapLedOn(static_cast<bf::Optical>(optical_state), milliseconds);
}

#if defined(BIRDHOUSE_HOST_BUILD)
void GateTestReset() { g_passed = false; }
#endif

}  // namespace mi
}  // namespace bh
