// Model-init recovery profile: gate around the model-only self-test.
//
// The boot-first console and the runtime are linked unchanged. Four of their
// calls are interposed at link time (GNU ld --wrap, see model_init.mk):
//
//   bh::RuntimeSelfTestModelAll()   AT+BIRDSELFTEST     gate, verdict, model lock
//   bh::RuntimeSelfTestModel(int)   AT+BIRDSELFTEST=n   gate, model lock
//   bh::RuntimePrintInfo()          AT+BIRDINFO?        one more identity line
//   bf::LedOn(Optical, ms)          main loop           two more LED patterns
//
// The self-test fills the model input with the frozen reference pattern scaled
// by the step number and runs inference. It uses no microphone, no PDM, no DMA
// and no audio buffer, and it never arms or consumes the capture gate.
#ifndef BIRDHOUSE_HIMAX_MODEL_INIT_MI_GATE_H_
#define BIRDHOUSE_HIMAX_MODEL_INIT_MI_GATE_H_

#include <cstdint>

namespace bh {
namespace mi {

// Largest |out_q - expected_q| the gate accepts. This profile computes with the
// SDK's reference arithmetic, the arithmetic that produced the frozen
// expectations, so every step must reproduce its expected value exactly. (The
// runtime's own "CLOSE" class, a difference of 1 or 2, locks the model here.)
const int kSelfTestTolerance = 0;

enum TestVerdict {
  kTestNotRun = 0,  // no complete eight-step sequence has finished in this boot
  kTestPass = 1,    // all eight steps ran and each output equalled its expectation
  kTestLocked = 2,  // the model is locked (bring-up, Invoke or self-test)
};

TestVerdict GateVerdict();
const char* TestVerdictName(TestVerdict verdict);

// LED, in addition to the boot-first patterns (bf_console.h):
//   5 blips per two seconds   the eight-step self-test passed in this boot
//   1 s on, 1 s off           the model is locked until reboot
// Transmit fault and active capture keep their patterns and their priority; an
// armed or used capture gate keeps its pattern unless the model is locked.
bool GateLedOn(int optical_state, uint32_t milliseconds);

#if defined(BIRDHOUSE_HOST_BUILD)
void GateTestReset();
#endif

}  // namespace mi
}  // namespace bh

#endif  // BIRDHOUSE_HIMAX_MODEL_INIT_MI_GATE_H_
