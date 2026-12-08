#include "firmware/himax_arc/model_recovery/gate.h"
#include "firmware/himax_arc/model_recovery/diagnostic.h"
#include <cstring>
#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/himax_arc/birdhouse/bh_runtime.h"
#include "firmware/himax_arc/birdhouse/bh_selftest_expected.h"
#include "firmware/himax_arc/boot_first/bf_console.h"
#include "firmware/himax_arc/boot_first/bf_pdm_guard.h"
#include "firmware/himax_arc/boot_first/bf_transport.h"

namespace recovery {
namespace {
enum TestState { fresh, used, passed };
TestState test;
constexpr uint32_t kFixtureCrc[bh::kSelfTestSteps] = {
    0x1699e7d0, 0xa076cc9c, 0x465e5d91, 0x40a36a19,
    0xe467f562, 0xe0553cc1, 0x7225c21b, 0x0605df04};
bool Starts(const char* line, const char* prefix) {
  return std::strncmp(line, prefix, std::strlen(prefix)) == 0;
}
}

bool Handle(const char* line) {
  if (std::strcmp(line, "AT+BIRDSELFTEST") == 0) {
    const auto& gate = bf::ConsoleGate();
    if (test != fresh || !gate.identity_served || gate.armed || gate.run_attempted ||
        bf::TxFaulted() || bh::RuntimePendingRuns() || bh::RuntimeState() != bh::kRunIdle ||
        bh::ModelReady() || bf::PdmGetReport().open_calls || bh_port_pdm_faulted()) {
      bh_port_printf("BIRDHOUSE GATE refused=model_test_unavailable\n");
      return true;
    }
    test = used;
    const auto truncated = bf::TxTruncatedLines();
    int worst = 0;
    for (int step = 1; step <= bh::kSelfTestSteps; ++step) {
      if (step == 1) {
        const auto status = bh::RuntimeEnsureModel();
        if (status != bh::kModelOk) {
          bh_port_printf("BIRDHOUSE MODELTEST FAIL stage=MODEL_INIT status=%s invokes=%lu\n",
                         bh::ModelStatusName(status), (unsigned long)bh::ModelGetInfo().invoke_count);
          return true;
        }
      }
      if (bf::TxFaulted() || truncated != bf::TxTruncatedLines()) {
        bh::ModelDeinit();
        return true;
      }
      BeginFixture();
      const int diff = bh::RuntimeSelfTestModel(step);
      EndFixture();
      const bool crc_ok = bh::RuntimeLastResult().feature_crc32 == kFixtureCrc[step - 1];
      if (diff < 0 || diff > 2 || !crc_ok) {
        bh::ModelDeinit();
        bh_port_printf("BIRDHOUSE MODELTEST FAIL stage=%s step=%d invokes=%lu\n",
                       diff < 0 ? "INVOKE" : (!crc_ok ? "FIXTURE_CRC" : "NUMERIC"), step,
                       (unsigned long)bh::ModelGetInfo().invoke_count);
        return true;
      }
      if (diff > worst) worst = diff;
    }
    if (bf::TxFaulted() || truncated != bf::TxTruncatedLines()) {
      bh::ModelDeinit();
      return true;
    }
    bh_port_printf("BIRDHOUSE MODELTEST PASS worst=%d ready=%d invokes=%lu state=%s pdm_open_calls=%lu armed=%d run_attempted=%d\n",
                   worst, bh::ModelReady(), (unsigned long)bh::ModelGetInfo().invoke_count,
                   bh::RunStateName(bh::RuntimeState()), (unsigned long)bf::PdmGetReport().open_calls,
                   gate.armed, gate.run_attempted);
    if (!bf::TxFaulted() && truncated == bf::TxTruncatedLines()) test = passed;
    return true;
  }
  if (Starts(line, "AT+BIRDSELFTEST=") || Starts(line, "AT+BIRDSYNTH=") ||
      (test != passed && (Starts(line, "AT+BIRDRUN") || Starts(line, "AT+BIRDDMA=")))) {
    bh_port_printf("BIRDHOUSE GATE refused=model_test_gate\n");
    return true;
  }
  return false;
}
#ifdef BIRDHOUSE_HOST_BUILD
void ResetTestGate() { test = fresh; }
#endif
}
