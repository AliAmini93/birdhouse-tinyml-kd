// Reuse the production console's existing host UART and PDM fakes.
#define main boot_first_regression_main
#include "firmware/himax_arc/tests/test_boot_first.cc"
#undef main
#include "firmware/himax_arc/model_recovery/diagnostic.h"

#include <cstdlib>
extern "C" __attribute__((used)) void mr_mli_eval_forbidden() { std::abort(); }

static void KernelReport(const char* format, ...) {
  va_list args;
  va_start(args, format);
  recovery::KernelMessage(format, args);
  va_end(args);
}

int main(int argc, char** argv) {
  FreshBoot();
  if (argc == 2 && std::strcmp(argv[1], "messages") == 0) {
    std::string expression(100, 'a');
    expression[1] = '\n';
    recovery::Begin(nullptr);
    recovery::Stage("PREPARE", 2);
    KernelReport("%s:%d %s was not true.", "must_not_escape", 123, expression.c_str());
    recovery::Error("FIRST", 384, 16, 1);
    recovery::Error("SECOND");
    BH_CHECK(!recovery::End(1));
    KernelReport("%s:%d %s", "must_not_escape", 456, "ignored");
    BH_CHECK(fake_uart::tx.empty());
    recovery::Print();
    BH_CHECK(Has(fake_uart::tx, "stage=PREPARE node=2"));
    BH_CHECK(Has(fake_uart::tx, "reason=FIRST detail=1"));
    BH_CHECK(!Has(fake_uart::tx, "SECOND") && !Has(fake_uart::tx, "must_not_escape"));
    BH_CHECK(Has(fake_uart::tx, "line=123 expression=a?") && Has(fake_uart::tx, "clipped=1"));
    BH_CHECK(!Has(fake_uart::tx, "456") && bf::TxTruncatedLines() == 0);
    BH_CHECK(NoPdmActivity());
    return bh_test::Finish("bounded_diagnostic");
  }
  BH_CHECK(NoPdmActivity());
  BH_CHECK(Has(Send("AT+BIRDSELFTEST"), "refused=model_test_unavailable"));
  BH_CHECK(Has(Send("AT+BIRDINFO?"), "ready=0 arena_size=262144 arena_used=0 invokes=0"));
  BH_CHECK(Has(Send("AT+BIRDDMA=1"), "refused=model_test_gate"));
  BH_CHECK(Has(Send("AT+BIRDRUN=1"), "refused=model_test_gate"));
  BH_CHECK(!bh::ModelReady() && !bf::ConsoleGate().run_attempted && NoPdmActivity());
  if (argc == 2 && std::strcmp(argv[1], "prepare-only") == 0) {
    // MLI binary workers are trap symbols in this native build. No Invoke.
    BH_CHECK(bh::RuntimeEnsureModel() == bh::kModelOk);
    std::fputs(fake_uart::tx.c_str(), stdout);
    BH_CHECK(bh::ModelReady() && bh::ModelGetInfo().invoke_count == 0);
    BH_CHECK(NoPdmActivity());
    return bh_test::Finish("native_target_prepare");
  }
  if (argc == 2 && std::strcmp(argv[1], "tiny") == 0) bh::RuntimeTestSetArenaLimit(32 * 1024);
  if (argc == 2 && std::strcmp(argv[1], "tx") == 0) fake_uart::mode = 2;
  const std::string out = Send("AT+BIRDSELFTEST");
  std::fputs(out.c_str(), stdout);
  BH_CHECK(NoPdmActivity() && !bf::ConsoleGate().armed && !bf::ConsoleGate().run_attempted);
  if (argc == 1) {
    BH_CHECK(Count(out, "BIRDHOUSE SELFTEST model step=") == 8);
    BH_CHECK(Count(out, "verdict=EXACT") == 8);
    BH_CHECK(Has(out, "stage=ALLOCATED"));
    BH_CHECK(Has(out, "conv=0 depthwise=0 mean=0 fc=0 logistic=0"));
    BH_CHECK(Has(out, "PASS worst=0 ready=1 invokes=8 state=DONE pdm_open_calls=0 armed=0 run_attempted=0"));
    BH_CHECK(bh::ModelReady() && bh::ModelGetInfo().invoke_count == 8);
  } else if (std::strcmp(argv[1], "tx") == 0) {
    BH_CHECK(bf::TxFaulted() && out.empty() && bh::ModelGetInfo().invoke_count == 0);
  } else {
    BH_CHECK(!Has(out, "MODELTEST PASS"));
    BH_CHECK(Has(out, "MODELTEST FAIL"));
    BH_CHECK(Has(out, argv[1][0] == 't' ? "stage=PLAN" : argv[1]));
    BH_CHECK(!bh::ModelReady());
    const unsigned expected_invokes = Has(out, "stage=NUMERIC") || Has(out, "stage=FIXTURE_CRC") ? 1 : 0;
    BH_CHECK(bh::ModelGetInfo().invoke_count == expected_invokes);
    BH_CHECK(Has(Send("AT+BIRDDMA=1"), "refused=model_test_gate"));
    BH_CHECK(Has(Send("AT+BIRDRUN=1"), "refused=model_test_gate"));
  }
  const auto invokes = bh::ModelGetInfo().invoke_count;
  BH_CHECK(!Has(Send("AT+BIRDSELFTEST"), "BIRDHOUSE SELFTEST model"));
  BH_CHECK(!Has(Send("AT+BIRDSELFTEST=1"), "step=1"));
  BH_CHECK(!Has(Send("AT+BIRDSYNTH=0"), "BIRDHOUSE SYNTH"));
  BH_CHECK(bh::ModelGetInfo().invoke_count == invokes && NoPdmActivity());
  if (argc == 1) {
    BH_CHECK(Has(Send("AT+BIRDRUN=1"), "refused=arm_required"));
    BH_CHECK(!bf::ConsoleGate().run_attempted && NoPdmActivity());
  } else if (Has(out, "stage=MODEL_INIT")) {
    BH_CHECK(!bh::ModelReady() && invokes == 0);
  }
  return bh_test::Finish("recovery_console");
}
