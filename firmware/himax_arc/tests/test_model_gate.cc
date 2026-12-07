// Model-init recovery profile through the unchanged boot-first console:
// transport, dispatcher, capture gate, PDM guard, runtime and preprocessing,
// with the guarded model wrapper (model_init/mi_model.cc) and the link-time
// gate (model_init/mi_gate.cc, four --wrap interpositions as in model_init.mk),
// over a fake UART, fake audio/DMA library and fake PDM driver.
//
//   make PROFILE=modelfix run-modelfix
//
// Host behaviour only; nothing here is device evidence.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <utility>

#include "firmware/himax_arc/birdhouse/bh_model.h"
#include "firmware/himax_arc/birdhouse/bh_pdm_diag.h"
#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/himax_arc/birdhouse/bh_runtime.h"
#include "firmware/himax_arc/birdhouse/bh_selftest_expected.h"
#include "firmware/himax_arc/boot_first/bf_console.h"
#include "firmware/himax_arc/boot_first/bf_pdm_guard.h"
#include "firmware/himax_arc/boot_first/bf_transport.h"
#include "firmware/himax_arc/model_init/mi_gate.h"
#include "firmware/himax_arc/model_init/mi_model.h"
#include "firmware/himax_arc/tests/bf_fake_pdm.h"
#include "firmware/himax_arc/tests/bh_test.h"
#include "firmware/himax_arc/tests/fake_aud_lib.h"

void bh_port_pdm_test_reset();

namespace mi = bh::mi;

// --- fake UART --------------------------------------------------------------
namespace fake_uart {
std::string tx;
std::deque<uint8_t> rx;
int mode = 0;  // 0 normal, 2 reports failure

void Reset() {
  tx.clear();
  rx.clear();
  mode = 0;
}
void Feed(const std::string& text) {
  for (size_t i = 0; i < text.size(); ++i) rx.push_back(static_cast<uint8_t>(text[i]));
}
}  // namespace fake_uart

extern "C" int bh_try_put(uint8_t byte) {
  if (fake_uart::mode == 2) return -1;
  fake_uart::tx += static_cast<char>(byte);
  return 1;
}

extern "C" int bh_try_get(uint8_t* byte) {
  if (fake_uart::rx.empty()) return 0;
  *byte = fake_uart::rx.front();
  fake_uart::rx.pop_front();
  return 1;
}

// --- platform services -------------------------------------------------------
uint64_t bh_port_now_us() {
  if (!fake_aud::running()) fake_aud::AdvanceTime(1000);
  return fake_aud::now_us();
}
BhPdmDmaStatus bh_port_pdm_diag_read_status() {
  const BhPdmDmaStatus s = {kBhPdmDiagValid, fake_aud::running() ? 1u : 0u,
                            fake_aud::counters().blocks_completed ? 1u : 0u, 0u,
                            fake_aud::pending() ? 1u : 0u};
  return s;
}
uint32_t bh_port_pdm_diag_read_word(const uint32_t* word) { return *word; }
bool bh_port_vendor_busy() { return false; }
uint32_t bh_port_irq_save() { return fake_aud::IrqSave(); }
void bh_port_irq_restore(uint32_t state) { fake_aud::IrqRestore(state); }
void bh_port_printf(const char* format, ...) {
  va_list args;
  va_start(args, format);
  bf::VPrintf(format, args);
  va_end(args);
}
void bh_port_print_platform_info() { bh_port_printf("BIRDHOUSE INFO platform=host\n"); }

// --- helpers -----------------------------------------------------------------
namespace {

size_t g_longest_line = 0;

void FreshBoot() {
  fake_aud::Reset();
  fake_pdm::Reset();
  fake_uart::Reset();
  bh_port_pdm_test_reset();
  bh::RuntimeTestReset();  // includes the model wrapper's reboot emulation
  bh::RuntimeTestSetArenaLimit(0);
  bf::TransportTestReset();
  bf::ConsoleTestReset();
  bf::PdmTestReset();
  mi::GateTestReset();
  mi::ModelTestClear();
}

void NoteLines(const std::string& text) {
  size_t start = 0;
  for (size_t end = text.find("\r\n"); end != std::string::npos;
       start = end + 2, end = text.find("\r\n", start)) {
    if (end - start > g_longest_line) g_longest_line = end - start;
  }
}

std::string Send(const std::string& command) {
  fake_uart::tx.clear();
  fake_uart::Feed(command + "\r");
  do {
    bf::ConsolePoll();
  } while (!fake_uart::rx.empty());
  NoteLines(fake_uart::tx);
  return fake_uart::tx;
}

bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

size_t Count(const std::string& text, const char* part) {
  size_t n = 0;
  for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
  return n;
}

// True when `first` occurs and `second` occurs after it.
bool InOrder(const std::string& text, const char* first, const char* second) {
  const size_t a = text.find(first);
  return a != std::string::npos && text.find(second, a) != std::string::npos;
}

// Nothing that touches audio hardware has happened.
bool NoPdmActivity() {
  return fake_pdm::trace().empty() && fake_pdm::counters().audio_inits == 0 &&
         fake_pdm::counters().enable_writes == 0 && fake_aud::counters().starts == 0 &&
         bf::PdmGetReport().status == bf::kPdmNeverInitialized &&
         bf::PdmGetReport().open_calls == 0;
}

bool CaptureGateUntouched() {
  return !bf::ConsoleGate().armed && !bf::ConsoleGate().run_attempted &&
         bh::RuntimePendingRuns() == 0 && bh::RuntimeState() != bh::kRunCapturing;
}

std::string DriveCapture(int max_blocks = 200) {
  fake_uart::tx.clear();
  bh::RuntimePoll();
  for (int i = 0; i < max_blocks && bh::RuntimeState() == bh::kRunCapturing; ++i) {
    fake_pdm::DmaInterrupt();
    bh::RuntimePoll();
  }
  NoteLines(fake_uart::tx);
  return fake_uart::tx;
}

// Two seconds of the main loop's LED call. bf::LedOn is referenced from this
// object file, so the linker routes it through the gate exactly as it does for
// the board's main loop.
struct Led {
  int rises;
  int on_ms;
};
Led Measure() {
  Led led = {0, 0};
  bool previous = false;
  for (uint32_t ms = 0; ms < 2000; ++ms) {
    const bool on = bf::LedOn(bf::ConsoleOptical(), ms);
    if (on && !previous) ++led.rises;
    if (on) ++led.on_ms;
    previous = on;
  }
  return led;
}

bool AllStepsExact(const std::string& out) {
  for (int step = 1; step <= bh::kSelfTestSteps; ++step) {
    char line[96];
    std::snprintf(line, sizeof(line), "BIRDHOUSE SELFTEST model step=%d out_q=%d expected_q=%d abs_diff=0 ",
                  step, bh::kSelfTestExpectedQ[step], bh::kSelfTestExpectedQ[step]);
    if (!Has(out, line)) return false;
  }
  return Count(out, "verdict=EXACT\r\n") == static_cast<size_t>(bh::kSelfTestSteps) + 1;
}

const char kGuardFresh[] =
    "BIRDHOUSE INFO guard=model-init kernels=reference stage=NOT_RUN locked=0 selftest=NOT_RUN "
    "invokes_ok=0\r\n";

}  // namespace

int main() {
  std::string out;

  BH_CASE("before the identity request the self-test is refused and nothing is started");
  FreshBoot();
  BH_CHECK(Send("AT+BIRDSELFTEST") == "BIRDHOUSE GATE refused=identity_required\r\n");
  out = Send("AT+BIRDSELFTEST=1");
  BH_CHECK(out == "BIRDHOUSE GATE refused=identity_required\r\n"
                  "BIRDHOUSE ERROR self-test step must be 1..8 and no capture active\r\n");
  BH_CHECK(!mi::ModelDiag().attempted && mi::ModelDiag().stage == mi::kStageNotRun);
  BH_CHECK(!bh::ModelReady() && bh::ModelGetInfo().arena_used == 0);
  BH_CHECK(mi::GateVerdict() == mi::kTestNotRun && NoPdmActivity() && CaptureGateUntouched());
  BH_CHECK(Measure().rises == 1 && Measure().on_ms < 200);  // idle pattern

  BH_CASE("identity: one more line inside the frame; no model bring-up, no PDM");
  out = Send("AT+BIRDINFO?");
  BH_CHECK(out.compare(0, 32, "BIRDHOUSE INFO BEGIN proto=bf1\r\n") == 0);
  BH_CHECK(Has(out, "build=BHF1-HOSTTEST profile=boot-first"));
  BH_CHECK(Has(out, "model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55"));
  BH_CHECK(Has(out, "model_bytes=59760") && Has(out, "ready=0 arena_size=262144 arena_used=0 invokes=0"));
  BH_CHECK(Count(out, kGuardFresh) == 1 && Count(out, "guard=model-init") == 1);
  BH_CHECK(InOrder(out, "guard=model-init", "BIRDHOUSE INFO END proto=bf1\r\n"));
  BH_CHECK(Has(out, "pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0"));
  BH_CHECK(!Has(out, "BIRDHOUSE MODEL ") && !Has(out, "MODELDIAG"));
  BH_CHECK(bf::ConsoleGate().identity_served && !mi::ModelDiag().attempted);
  BH_CHECK(NoPdmActivity() && CaptureGateUntouched());
  BH_CHECK(Measure().rises == 2);  // identity pattern
  std::fputs(out.c_str(), stdout);

  BH_CASE("AT+BIRDSELFTEST: bring-up, eight frozen inputs, exact outputs, PASS");
  out = Send("AT+BIRDSELFTEST");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=READY status=OK locked=0 nodes=15 inits=15 prepares=15 "
                    "fail_node=-1 fail_op=UNKNOWN fail_opver=-1 fail_status=-1 temp_open=0 "
                    "reset_refused=0\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG arena size=262144 head=140000 tail="));
  BH_CHECK(Has(out, " refused=NONE refused_bytes=0 refused_align=0 refused_free=0 kernels=reference "
                    "vendor_text=stripped\r\n"));
  BH_CHECK(Count(out, "BIRDHOUSE MODELDIAG") == 2);
  BH_CHECK(Has(out, "BIRDHOUSE MODEL status=OK arena_size=262144 arena_used="));
  BH_CHECK(!Has(out, "arena_used=0\r\n"));
  BH_CHECK(AllStepsExact(out));
  BH_CHECK(Has(out, "BIRDHOUSE SELFTEST summary steps=8 exact=8 close=0 mismatch=0 max_abs_diff=0 "
                    "verdict=EXACT\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=PASS steps=8 max_abs_diff=0 tolerance=0 elapsed_ms="));
  BH_CHECK(Has(out, " stage=READY locked=0 ready=1 invokes=8 armed=0 run_attempted=0 "
                    "pdm=NEVER_INITIALIZED pdm_open_calls=0\r\n"));
  BH_CHECK(InOrder(out, "BIRDHOUSE MODELDIAG stage=READY", "BIRDHOUSE MODEL status=OK"));
  BH_CHECK(InOrder(out, "BIRDHOUSE MODEL status=OK", "BIRDHOUSE SELFTEST model step=1 "));
  BH_CHECK(InOrder(out, "BIRDHOUSE SELFTEST summary", "BIRDHOUSE MODELTEST verdict=PASS"));
  BH_CHECK(out.size() >= 2 && out.compare(out.size() - 2, 2, "\r\n") == 0);
  BH_CHECK(out.rfind("BIRDHOUSE MODELTEST") == out.rfind("BIRDHOUSE "));  // the verdict is the last line
  BH_CHECK(mi::GateVerdict() == mi::kTestPass && bh::ModelReady() && !mi::ModelLocked());
  BH_CHECK(mi::ModelDiag().invokes_ok == 8 && bh::ModelGetInfo().invoke_count == 8);
  BH_CHECK(NoPdmActivity() && CaptureGateUntouched());
  BH_CHECK(bf::TxTruncatedLines() == 0 && !bf::TxFaulted());
  {
    const Led led = Measure();
    BH_CHECK(led.rises == 5 && led.on_ms == 400);  // pass pattern
  }

  BH_CASE("after a pass: identity reports it; the state is not reset");
  out = Send("AT+BIRDINFO?");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(Has(out, "BIRDHOUSE INFO guard=model-init kernels=reference stage=READY locked=0 "
                    "selftest=PASS invokes_ok=8\r\n"));
  BH_CHECK(Has(out, "ready=1 arena_size=262144") && Has(out, "invokes=8"));
  BH_CHECK(Has(out, "pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0"));
  out = Send("AT+BIRDLAST?");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(Has(out, "state=DONE") && Has(out, "out_q=116"));
  BH_CHECK(NoPdmActivity() && CaptureGateUntouched());

  BH_CASE("after a pass: a repeated self-test runs again and does not bring the model up twice");
  out = Send("AT+BIRDSELFTEST");
  BH_CHECK(!Has(out, "MODELDIAG") && AllStepsExact(out));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=PASS steps=8 max_abs_diff=0"));
  BH_CHECK(Has(out, "ready=1 invokes=16 armed=0 run_attempted=0 pdm=NEVER_INITIALIZED"));
  BH_CHECK(mi::ModelDiag().inits == 15 && mi::ModelDiag().prepares == 15);

  BH_CASE("after a pass: the guarded capture path is unchanged (arm, run, model before PDM)");
  BH_CHECK(Send("AT+BIRDRUN=1") == "BIRDHOUSE RUN queued=0 rc=-4\r\nBIRDHOUSE GATE refused=arm_required\r\n");
  BH_CHECK(NoPdmActivity());
  BH_CHECK(Send("AT+BIRDDMA=1") == "BIRDHOUSE DMA arm_rc=0 capture_queued=0\r\n");
  BH_CHECK(NoPdmActivity() && Measure().rises == 3);  // armed pattern, not the pass pattern
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(Has(out, "BIRDHOUSE PDMINIT status=READY audio_rc=0 open_calls=1 register_calls=1"));
  BH_CHECK(Has(out, "BIRDHOUSE RUN queued=1 rc=0\r\n") && !Has(out, "MODELDIAG"));
  BH_CHECK(Measure().on_ms == 2000);  // capture: steady
  out = DriveCapture();
  BH_CHECK(Has(out, "source=MIC state=DONE") && Has(out, "samples=80000"));
  BH_CHECK(bh::ModelGetInfo().invoke_count == 17 && mi::ModelDiag().invokes_ok == 17);
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 1 &&
           fake_aud::counters().stops == 1);
  BH_CHECK(Measure().rises == 4);  // done pattern
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(out == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");
  out = Send("AT+BIRDSELFTEST");
  BH_CHECK(out == "BIRDHOUSE ERROR busy\r\n");  // the PDM block is quarantined after its one use
  BH_CHECK(bh::ModelGetInfo().invoke_count == 17);

  BH_CASE("capture as the first model use: bring-up is reported before any PDM call");
  FreshBoot();
  Send("AT+BIRDINFO?");
  Send("AT+BIRDDMA=1");
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(InOrder(out, "BIRDHOUSE MODELDIAG stage=READY", "BIRDHOUSE MODEL status=OK"));
  BH_CHECK(InOrder(out, "BIRDHOUSE MODEL status=OK", "BIRDHOUSE PDMINIT status=READY"));
  BH_CHECK(Has(out, "BIRDHOUSE RUN queued=1 rc=0\r\n"));
  bh::RuntimePoll();
  BH_CHECK(Send("AT+BIRDSELFTEST") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(Send("AT+BIRDSELFTEST=3") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(mi::ModelDiag().invokes_ok == 0 && mi::GateVerdict() == mi::kTestNotRun);
  out = DriveCapture();
  BH_CHECK(Has(out, "source=MIC state=DONE") && mi::ModelDiag().invokes_ok == 1);

  BH_CASE("capture as the first model use, bring-up fails: refused before PDM, attempt used");
  FreshBoot();
  Send("AT+BIRDINFO?");
  Send("AT+BIRDDMA=1");
  mi::ModelTestFailNode(3, 1);  // node 1 keeps a temporary buffer: the board's failure class
  out = Send("AT+BIRDRUN=1");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=TEMP_LEAK status=ALLOCATE_TENSORS locked=1 nodes=15 "
                    "inits=15 prepares=1 fail_node=1 fail_op=DEPTHWISE_CONV_2D fail_opver=3 "
                    "fail_status=0 temp_open=1 reset_refused=0\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODEL status=ALLOCATE_TENSORS arena_size=262144 arena_used=0\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE RUN queued=0 rc=-6\r\nBIRDHOUSE GATE refused=model_init\r\n"));
  BH_CHECK(NoPdmActivity() && bf::ConsoleGate().run_attempted);
  BH_CHECK(mi::ModelLocked() && !bh::ModelReady() && mi::GateVerdict() == mi::kTestLocked);
  out = Send("AT+BIRDSELFTEST");
  BH_CHECK(out.compare(0, 37, "BIRDHOUSE GATE refused=model_locked\r\n") == 0);
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=TEMP_LEAK") && !Has(out, "SELFTEST model"));
  BH_CHECK(mi::ModelDiag().inits == 15 && mi::ModelDiag().prepares == 1 && NoPdmActivity());
  {
    const Led led = Measure();
    BH_CHECK(led.rises == 1 && led.on_ms == 1000);  // locked pattern
  }

  BH_CASE("self-test with a failing bring-up: stage, node and operator; locked; no capture");
  FreshBoot();
  Send("AT+BIRDINFO?");
  mi::ModelTestFailNode(0, 3);  // Prepare of node 3 reports an error
  out = Send("AT+BIRDSELFTEST");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=PREPARE status=ALLOCATE_TENSORS locked=1 nodes=15 "
                    "inits=15 prepares=3 fail_node=3 fail_op=DEPTHWISE_CONV_2D fail_opver=3 "
                    "fail_status=1 temp_open=0 reset_refused=0\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODEL status=ALLOCATE_TENSORS arena_size=262144 arena_used=0\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE SELFTEST summary verdict=NOT_RUN step=1\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=LOCKED steps=0 max_abs_diff=-1 tolerance=0 elapsed_ms="));
  BH_CHECK(Has(out, " stage=PREPARE locked=1 ready=0 invokes=0 armed=0 run_attempted=0 "
                    "pdm=NEVER_INITIALIZED pdm_open_calls=0\r\n"));
  BH_CHECK(!Has(out, "SELFTEST model step=") && !Has(out, "verdict=PASS"));
  BH_CHECK(mi::GateVerdict() == mi::kTestLocked && !bh::ModelReady());
  mi::ModelTestClear();  // the cause is gone; the lock is not
  out = Send("AT+BIRDSELFTEST=1");
  BH_CHECK(out.compare(0, 37, "BIRDHOUSE GATE refused=model_locked\r\n") == 0);
  BH_CHECK(Has(out, "fail_node=3 fail_op=DEPTHWISE_CONV_2D"));
  BH_CHECK(mi::ModelDiag().inits == 15 && mi::ModelDiag().prepares == 3);  // no second bring-up
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "BIRDHOUSE INFO guard=model-init kernels=reference stage=PREPARE locked=1 "
                    "selftest=LOCKED invokes_ok=0\r\n"));
  BH_CHECK(Has(out, "ready=0 arena_size=262144 arena_used=0 invokes=0"));
  BH_CHECK(Send("AT+BIRDDMA=1") == "BIRDHOUSE DMA arm_rc=0 capture_queued=0\r\n");
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(Has(out, "BIRDHOUSE RUN queued=0 rc=-6\r\nBIRDHOUSE GATE refused=model_init\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=PREPARE"));
  out = Send("AT+BIRDSYNTH=0");
  BH_CHECK(Has(out, "state=FAILED") && !Has(out, "decision=NON-BIRD out_q=-100"));
  BH_CHECK(NoPdmActivity() && mi::ModelDiag().invokes_ok == 0 && mi::ModelDiag().prepares == 3);
  BH_CHECK(Measure().rises == 1 && Measure().on_ms == 1000);

  BH_CASE("self-test with an arena below the guard's minimum: stage ARENA, locked");
  FreshBoot();
  Send("AT+BIRDINFO?");
  bh::RuntimeTestSetArenaLimit(8192);
  out = Send("AT+BIRDSELFTEST");
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=ARENA status=ALLOCATE_TENSORS locked=1 nodes=15 inits=0 "
                    "prepares=0"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG arena size=8192 head=0 tail=0 free=8192 refused=NONE"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=LOCKED steps=0") && Has(out, " stage=ARENA locked=1 ready=0"));
  BH_CHECK(NoPdmActivity() && CaptureGateUntouched());

  BH_CASE("self-test with a kernel error during Invoke: stage INVOKE with node and operator; locked");
  FreshBoot();
  Send("AT+BIRDINFO?");
  mi::ModelTestFailNode(2, 6);
  out = Send("AT+BIRDSELFTEST");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=READY status=OK locked=0"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=INVOKE status=OK locked=1"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG invoke fail_node=6 fail_op=CONV_2D fail_opver=3 fail_status=1 "
                    "invokes_ok=0\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE SELFTEST summary verdict=NOT_RUN step=1\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=LOCKED steps=0 max_abs_diff=-1"));
  BH_CHECK(Has(out, " stage=INVOKE locked=1 ready=0 invokes=0 "));
  BH_CHECK(!Has(out, "verdict=EXACT") && !Has(out, "verdict=PASS"));
  mi::ModelTestClear();
  out = Send("AT+BIRDSELFTEST");
  BH_CHECK(out.compare(0, 37, "BIRDHOUSE GATE refused=model_locked\r\n") == 0);
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG invoke fail_node=6") && mi::ModelDiag().invokes_ok == 0);
  BH_CHECK(NoPdmActivity() && CaptureGateUntouched());

  BH_CASE("an output that differs by one count is not a pass: locked, capture refused");
  FreshBoot();
  Send("AT+BIRDINFO?");
  mi::ModelTestSkewOutput(1);
  out = Send("AT+BIRDSELFTEST");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(Count(out, " abs_diff=1 feature_crc=") == 8 && Count(out, "verdict=CLOSE\r\n") == 9);
  BH_CHECK(Has(out, "BIRDHOUSE SELFTEST summary steps=8 exact=0 close=8 mismatch=0 max_abs_diff=1"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=SELFTEST status=OK locked=1"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG selftest step=-1 abs_diff=1 invokes_ok=8\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=LOCKED steps=8 max_abs_diff=1 tolerance=0 elapsed_ms="));
  BH_CHECK(Has(out, " stage=SELFTEST locked=1 ready=0 invokes=8 armed=0 run_attempted=0 "
                    "pdm=NEVER_INITIALIZED pdm_open_calls=0\r\n"));
  BH_CHECK(!Has(out, "verdict=PASS") && mi::GateVerdict() == mi::kTestLocked);
  mi::ModelTestClear();
  out = Send("AT+BIRDSELFTEST");
  BH_CHECK(out.compare(0, 37, "BIRDHOUSE GATE refused=model_locked\r\n") == 0);
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG selftest step=-1 abs_diff=1 invokes_ok=8\r\n"));
  out = Send("AT+BIRDSELFTEST=3");
  BH_CHECK(out.compare(0, 37, "BIRDHOUSE GATE refused=model_locked\r\n") == 0);
  BH_CHECK(Has(out, "BIRDHOUSE ERROR self-test step must be 1..8 and no capture active\r\n"));
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "guard=model-init kernels=reference stage=SELFTEST locked=1 selftest=LOCKED "
                    "invokes_ok=8\r\n"));
  BH_CHECK(Has(out, "ready=0 "));
  Send("AT+BIRDDMA=1");
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(Has(out, "BIRDHOUSE RUN queued=0 rc=-6\r\nBIRDHOUSE GATE refused=model_init\r\n"));
  BH_CHECK(NoPdmActivity() && mi::ModelDiag().invokes_ok == 8 && mi::ModelDiag().inits == 15);
  BH_CHECK(Measure().rises == 1 && Measure().on_ms == 1000);

  BH_CASE("single step: reported, never the pass verdict; a wrong step locks with its number");
  FreshBoot();
  Send("AT+BIRDINFO?");
  BH_CHECK(Send("AT+BIRDSELFTEST=9") ==
           "BIRDHOUSE ERROR self-test step must be 1..8 and no capture active\r\n");
  out = Send("AT+BIRDSELFTEST=0");
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=NOT_RUN steps=0 max_abs_diff=-1"));
  BH_CHECK(!mi::ModelDiag().attempted);
  out = Send("AT+BIRDSELFTEST=4");
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG stage=READY status=OK locked=0"));
  BH_CHECK(Has(out, "BIRDHOUSE SELFTEST model step=4 out_q=12 expected_q=12 abs_diff=0 "));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=STEP_OK steps=1 max_abs_diff=0 tolerance=0 elapsed_ms="));
  BH_CHECK(Has(out, " stage=READY locked=0 ready=1 invokes=1 armed=0 run_attempted=0 "));
  for (int step = 1; step <= bh::kSelfTestSteps; ++step) {
    char command[32];
    std::snprintf(command, sizeof(command), "AT+BIRDSELFTEST=%d", step);
    BH_CHECK(Has(Send(command), "verdict=STEP_OK steps=1 max_abs_diff=0"));
  }
  BH_CHECK(mi::GateVerdict() == mi::kTestNotRun && Measure().rises == 2);
  BH_CHECK(Has(Send("AT+BIRDINFO?"), "stage=READY locked=0 selftest=NOT_RUN invokes_ok=9\r\n"));
  mi::ModelTestSkewOutput(3);
  out = Send("AT+BIRDSELFTEST=2");
  BH_CHECK(Has(out, "step=2 out_q=-122 expected_q=-125 abs_diff=3 ") && Has(out, "verdict=MISMATCH\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELDIAG selftest step=2 abs_diff=3 invokes_ok=10\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE MODELTEST verdict=LOCKED steps=1 max_abs_diff=3 "));
  BH_CHECK(mi::GateVerdict() == mi::kTestLocked && NoPdmActivity() && CaptureGateUntouched());

  BH_CASE("transmit fault: nothing new is started; the fault pattern keeps priority");
  FreshBoot();
  Send("AT+BIRDINFO?");
  fake_uart::mode = 2;
  Send("AT+NOPE");  // the error reply cannot be sent: sticky fault
  BH_CHECK(bf::TxFaulted());
  fake_uart::mode = 0;
  BH_CHECK(Send("AT+BIRDSELFTEST").empty() && Send("AT+BIRDSELFTEST=1").empty());
  BH_CHECK(!mi::ModelDiag().attempted && mi::GateVerdict() == mi::kTestNotRun && NoPdmActivity());
  BH_CHECK(Measure().rises == 10);
  // The link fails while the test is running: it finishes (bounded work), the
  // verdict cannot be reported, the LED shows the transmit fault.
  FreshBoot();
  Send("AT+BIRDINFO?");
  fake_uart::mode = 2;
  BH_CHECK(Send("AT+BIRDSELFTEST").empty());
  BH_CHECK(bf::TxFaulted() && mi::ModelDiag().invokes_ok == 8 && NoPdmActivity());
  BH_CHECK(Measure().rises == 10);
  // A locked model does not hide the transmit fault either.
  FreshBoot();
  Send("AT+BIRDINFO?");
  mi::ModelTestFailNode(0, 0);
  Send("AT+BIRDSELFTEST");
  BH_CHECK(mi::ModelLocked() && Measure().on_ms == 1000);
  fake_uart::mode = 2;
  Send("AT+NOPE");
  BH_CHECK(bf::TxFaulted() && Measure().rises == 10);

  BH_CASE("LED patterns of the profile are distinct from each other and from the earlier ones");
  {
    // rises per two seconds / milliseconds on
    int seen[11] = {0};
    const bf::Optical states[] = {bf::kOptIdle, bf::kOptIdentity, bf::kOptArmed, bf::kOptDone};
    FreshBoot();  // gate: not run, not locked
    for (int s = 0; s < 4; ++s) {
      int rises = 0;
      bool previous = false;
      for (uint32_t ms = 0; ms < 2000; ++ms) {
        const bool on = mi::GateLedOn(states[s], ms);
        if (on && !previous) ++rises;
        previous = on;
      }
      BH_CHECK(rises == s + 1);  // unchanged while the gate has nothing to say
      ++seen[rises];
    }
    ++seen[5];   // pass pattern, measured above
    ++seen[10];  // transmit fault, measured above
    for (int i = 0; i < 11; ++i) BH_CHECK(seen[i] <= 1);
    // Locked is the only pattern with one long phase (1000 ms on); idle is one 80 ms blip.
    int idle_on = 0;
    for (uint32_t ms = 0; ms < 2000; ++ms) idle_on += mi::GateLedOn(bf::kOptIdle, ms) ? 1 : 0;
    BH_CHECK(idle_on == 80);
  }

  BH_CASE("every line fits the transport");
  std::printf("  longest_line=%zu limit=%d\n", g_longest_line, static_cast<int>(bf::kTxLineBytes) - 1);
  BH_CHECK(g_longest_line != 0 && g_longest_line < static_cast<size_t>(bf::kTxLineBytes) - 1);

  std::printf("RESULT {\"longest_line\":%zu}\n", g_longest_line);
  return bh_test::Finish("model_gate");
}
