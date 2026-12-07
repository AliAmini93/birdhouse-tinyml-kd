// Boot-first application: real transport, dispatcher, PDM guard, PDM port,
// runtime, preprocessing and model, over a fake UART, fake audio/DMA library and
// fake PDM driver. Host behaviour only; nothing here is device evidence.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <utility>

#include "firmware/himax_arc/birdhouse/bh_pdm_diag.h"
#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/himax_arc/birdhouse/bh_runtime.h"
#include "firmware/himax_arc/boot_first/bf_console.h"
#include "firmware/himax_arc/boot_first/bf_pdm_guard.h"
#include "firmware/himax_arc/boot_first/bf_transport.h"
#include "firmware/himax_arc/tests/bf_fake_pdm.h"
#include "firmware/himax_arc/tests/bh_test.h"
#include "firmware/himax_arc/tests/fake_aud_lib.h"
#include "firmware/model/student_final_int8_model_data.h"

void bh_port_pdm_test_reset();

// --- fake UART --------------------------------------------------------------
namespace fake_uart {
std::string tx;
std::deque<std::pair<uint8_t, bool> > rx;  // byte, line error
uint32_t busy_per_byte = 0;
uint32_t busy_left = 0;
uint32_t put_calls = 0;
int mode = 0;  // 0 normal, 1 always busy, 2 reports failure
std::string inject_on_busy;  // arrives while the transmitter is waiting

void Reset() {
  tx.clear();
  rx.clear();
  inject_on_busy.clear();
  busy_per_byte = busy_left = put_calls = 0;
  mode = 0;
}
void Feed(const std::string& text) {
  for (size_t i = 0; i < text.size(); ++i)
    rx.push_back(std::make_pair(static_cast<uint8_t>(text[i]), false));
}
}  // namespace fake_uart

extern "C" int bh_try_put(uint8_t byte) {
  ++fake_uart::put_calls;
  if (fake_uart::mode == 2) return -1;
  if (fake_uart::mode == 1) return 0;
  if (fake_uart::busy_left > 0) {
    --fake_uart::busy_left;
    if (!fake_uart::inject_on_busy.empty()) {
      fake_uart::Feed(fake_uart::inject_on_busy.substr(0, 1));
      fake_uart::inject_on_busy.erase(0, 1);
    }
    return 0;
  }
  fake_uart::tx += static_cast<char>(byte);
  fake_uart::busy_left = fake_uart::busy_per_byte;
  return 1;
}

extern "C" int bh_try_get(uint8_t* byte) {
  if (fake_uart::rx.empty()) return 0;
  *byte = fake_uart::rx.front().first;
  const bool bad = fake_uart::rx.front().second;
  fake_uart::rx.pop_front();
  return bad ? -1 : 1;
}

// --- platform services -------------------------------------------------------
uint64_t bh_port_now_us() {
  // Time moves on its own only while no DMA is armed, so that the shutdown
  // observation window can complete without disturbing capture intervals.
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

void FreshBoot() {
  fake_aud::Reset();
  fake_pdm::Reset();
  fake_uart::Reset();
  bh_port_pdm_test_reset();
  bh::RuntimeTestReset();
  bf::TransportTestReset();
  bf::ConsoleTestReset();
  bf::PdmTestReset();
}

// One line, polled as the main loop would until the receiver has taken it all
// (a poll reads at most kRxPerPump bytes).
std::string Send(const std::string& command) {
  fake_uart::tx.clear();
  fake_uart::Feed(command + "\r");
  do {
    bf::ConsolePoll();
  } while (!fake_uart::rx.empty());
  return fake_uart::tx;
}

bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

size_t Count(const std::string& text, const char* part) {
  size_t n = 0;
  for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
  return n;
}

// Nothing that touches audio hardware has happened.
bool NoPdmActivity() {
  return fake_pdm::trace().empty() && fake_pdm::counters().audio_inits == 0 &&
         fake_pdm::counters().enable_writes == 0 && fake_aud::counters().starts == 0 &&
         bf::PdmGetReport().status == bf::kPdmNeverInitialized &&
         bf::PdmGetReport().open_calls == 0;
}

std::string ArmedRun() {
  Send("AT+BIRDINFO?");
  Send("AT+BIRDDMA=1");
  return Send("AT+BIRDRUN=1");
}

// Delivers DMA interrupts through the guard until the run ends.
std::string DriveCapture(int max_blocks = 200) {
  fake_uart::tx.clear();
  bh::RuntimePoll();
  for (int i = 0; i < max_blocks && bh::RuntimeState() == bh::kRunCapturing; ++i) {
    fake_pdm::DmaInterrupt();
    bh::RuntimePoll();
  }
  return fake_uart::tx;
}

}  // namespace

int main() {
  BH_CASE("transmit expands newlines and is bounded");
  FreshBoot();
  BH_CHECK(bf::TxWrite("a\nb\n", 4));
  BH_CHECK(fake_uart::tx == "a\r\nb\r\n");
  fake_uart::busy_per_byte = bf::kTxPollsPerByte - 1;
  fake_uart::busy_left = fake_uart::busy_per_byte;
  BH_CHECK(bf::TxWrite("x", 1));
  FreshBoot();
  fake_uart::mode = 1;
  BH_CHECK(!bf::TxWrite("abc", 3));
  BH_CHECK(fake_uart::put_calls == bf::kTxPollsPerByte);
  BH_CHECK(bf::TxFaulted());
  fake_uart::mode = 0;
  BH_CHECK(!bf::TxWrite("later", 5));
  BH_CHECK(fake_uart::put_calls == bf::kTxPollsPerByte && fake_uart::tx.empty());
  FreshBoot();
  fake_uart::mode = 2;
  BH_CHECK(!bf::TxWrite("abc", 3));
  BH_CHECK(fake_uart::put_calls == 1 && bf::TxFaulted());

  BH_CASE("long lines are cut and terminated");
  FreshBoot();
  bh_port_printf("%0500d\n", 7);
  BH_CHECK(fake_uart::tx.size() == bf::kTxLineBytes - 1 + 2);
  BH_CHECK(Has(fake_uart::tx, "\r\n") && bf::TxTruncatedLines() == 1);

  BH_CASE("bytes arriving during a transmit wait are kept");
  FreshBoot();
  fake_uart::busy_per_byte = 2;
  fake_uart::busy_left = 2;
  fake_uart::inject_on_busy = "AT+BIRDLAST?\r";
  BH_CHECK(bf::TxWrite("0123456789012345678901234567890\n", 32));
  fake_uart::tx.clear();
  bf::ConsolePoll();
  BH_CHECK(Has(fake_uart::tx, "BIRDHOUSE RESULT seq=0"));

  BH_CASE("boot marker repeats until the first line and is not an identity reply");
  FreshBoot();
  bf::ConsoleMarker(5000);
  bf::ConsoleMarker(5000 + bf::kMarkerPeriodUs - 1);
  BH_CHECK(Count(fake_uart::tx, "BIRDHOUSE BOOT build=BHF1-HOSTTEST n=1 pdm=NEVER_INITIALIZED\r\n") == 1);
  BH_CHECK(Count(fake_uart::tx, "BIRDHOUSE BOOT") == 1);
  bf::ConsoleMarker(5000 + bf::kMarkerPeriodUs);
  BH_CHECK(Has(fake_uart::tx, " n=2 "));
  BH_CHECK(!Has(fake_uart::tx, "BIRDHOUSE INFO"));
  BH_CHECK(!bf::ConsoleGate().identity_served);
  Send("");  // an empty line is not a command
  fake_uart::tx.clear();
  bf::ConsoleMarker(5000 + 2 * bf::kMarkerPeriodUs);
  BH_CHECK(Has(fake_uart::tx, "BIRDHOUSE BOOT"));
  Send("AT+NOPE");
  fake_uart::tx.clear();
  bf::ConsoleMarker(90000000);
  BH_CHECK(fake_uart::tx.empty());
  BH_CHECK(NoPdmActivity());

  BH_CASE("identity request: framed reply, no PDM and no model arena");
  FreshBoot();
  fake_uart::Feed("AT+BIRDINFO?");
  bf::ConsolePoll();
  BH_CHECK(fake_uart::tx.empty() && !bf::ConsoleGate().identity_served);  // no CR yet
  fake_uart::Feed("\n\r");
  bf::ConsolePoll();
  std::string out = fake_uart::tx;
  BH_CHECK(out.compare(0, 36, "BIRDHOUSE INFO BEGIN proto=bf1\r\nBIRD") == 0);
  BH_CHECK(Has(out, "BIRDHOUSE INFO END proto=bf1\r\n"));
  BH_CHECK(Has(out, "build=BHF1-HOSTTEST profile=boot-first source_sha256=host-test-build"));
  BH_CHECK(Has(out, "model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55"));
  char crc[160];
  std::snprintf(crc, sizeof(crc), "model_bytes=59760 model_crc=%08lx ready=0 arena_size=262144 arena_used=0 invokes=0",
                static_cast<unsigned long>(bh::Crc32(birdhouse::g_student_final_int8_model_data,
                                                     birdhouse::g_student_final_int8_model_data_len)));
  BH_CHECK(Has(out, crc));
  std::printf("  identity %s\n", crc);
  BH_CHECK(Has(out, "samples=80000 rate=16000"));
  BH_CHECK(Has(out, "in_scale=0.0200184378772974 in_zp=-67 in_index=0"));
  BH_CHECK(Has(out, "out_scale=0.00390625 out_zp=-128 out_index=42"));
  BH_CHECK(Has(out, "threshold=0.673462986946106"));
  BH_CHECK(Has(out, "pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0"));
  BH_CHECK(!Has(out, "BIRDHOUSE MODEL"));
  BH_CHECK(Count(out, "\n") == Count(out, "\r\n") && bf::TxTruncatedLines() == 0);
  BH_CHECK(bf::ConsoleGate().identity_served);
  BH_CHECK(NoPdmActivity());
  std::fputs(out.c_str(), stdout);

  BH_CASE("identity is not marked served when transmit fails");
  FreshBoot();
  fake_uart::mode = 2;
  Send("AT+BIRDINFO?");
  BH_CHECK(!bf::ConsoleGate().identity_served);
  BH_CHECK(bf::ConsoleOptical() == bf::kOptTxFault);

  BH_CASE("framing: invalid, overlong, unknown, one line per poll");
  FreshBoot();
  BH_CHECK(Send(std::string(bf::kLineMax + 1, 'A')) == "BIRDHOUSE ERROR line=overlong\r\n");
  BH_CHECK(Send(std::string(bf::kLineMax, 'A')) == "BIRDHOUSE ERROR unknown_command\r\n");
  BH_CHECK(Send("AT+BIRD\x01INFO?") == "BIRDHOUSE ERROR line=invalid\r\n");
  BH_CHECK(Send("AT+BIRDINFO?\x80") == "BIRDHOUSE ERROR line=invalid\r\n");
  BH_CHECK(Send("at+birdinfo?") == "BIRDHOUSE ERROR unknown_command\r\n");
  BH_CHECK(Send(" AT+BIRDINFO?") == "BIRDHOUSE ERROR unknown_command\r\n");
  BH_CHECK(Send("AT+BIRDINFO? ") == "BIRDHOUSE ERROR unknown_command\r\n");
  BH_CHECK(Send("AT+BIRDINFO") == "BIRDHOUSE ERROR unknown_command\r\n");
  fake_uart::tx.clear();
  fake_uart::Feed("AT+BIRD");
  fake_uart::rx.push_back(std::make_pair(static_cast<uint8_t>('I'), true));  // UART line error
  fake_uart::Feed("NFO?\r");
  bf::ConsolePoll();
  BH_CHECK(fake_uart::tx == "BIRDHOUSE ERROR line=invalid\r\n");
  BH_CHECK(!bf::ConsoleGate().identity_served);
  fake_uart::tx.clear();
  fake_uart::Feed("AT+NOPE\rAT+NOPE\r");
  bf::ConsolePoll();
  BH_CHECK(Count(fake_uart::tx, "unknown_command") == 1);
  bf::ConsolePoll();
  BH_CHECK(Count(fake_uart::tx, "unknown_command") == 2);

  BH_CASE("receive overflow rejects both sides of the gap and then recovers");
  FreshBoot();
  // The ring fills only while a transmit wait pumps the receiver. It holds
  // kRxRing - 1 bytes: here, one whole line; "XYZ" is lost behind it.
  fake_uart::Feed(std::string(bf::kRxRing - 2, 'A') + "\rXYZ");
  fake_uart::busy_per_byte = fake_uart::busy_left = 1;
  BH_CHECK(bf::TxWrite("0123456789012345", 16));
  BH_CHECK(fake_uart::rx.empty() && bf::RxLost() == 3);
  fake_uart::busy_per_byte = fake_uart::busy_left = 0;
  fake_uart::tx.clear();
  bf::ConsolePoll();
  BH_CHECK(fake_uart::tx == "BIRDHOUSE ERROR line=invalid\r\n");
  // The first line after the gap could be the tail of a lost one: rejected too.
  BH_CHECK(Send("AT+BIRDINFO?") == "BIRDHOUSE ERROR line=invalid\r\n");
  BH_CHECK(!bf::ConsoleGate().identity_served);
  BH_CHECK(Has(Send("AT+BIRDINFO?"), "BIRDHOUSE INFO END"));
  BH_CHECK(Has(fake_uart::tx, "rx_lost=3"));

  BH_CASE("capture gate: identity, then arm, then run; nothing starts early");
  FreshBoot();
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(out == "BIRDHOUSE RUN queued=0 rc=-3\r\nBIRDHOUSE GATE refused=identity_required\r\n");
  out = Send("AT+BIRDRUN");
  BH_CHECK(Has(out, "rc=-3"));
  out = Send("AT+BIRDDMA=1");
  BH_CHECK(out == "BIRDHOUSE DMA arm_rc=-3 capture_queued=0\r\nBIRDHOUSE GATE refused=identity_required\r\n");
  Send("AT+BIRDINFO?");
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(out == "BIRDHOUSE RUN queued=0 rc=-4\r\nBIRDHOUSE GATE refused=arm_required\r\n");
  BH_CHECK(Send("AT+BIRDRUN=2") == "BIRDHOUSE ERROR bad run count\r\n");
  BH_CHECK(Send("AT+BIRDRUN=4294967297") == "BIRDHOUSE ERROR bad run count\r\n");
  BH_CHECK(Send("AT+BIRDRUN=") == "BIRDHOUSE ERROR bad run count\r\n");
  BH_CHECK(Send("AT+BIRDDMA=2") == "BIRDHOUSE DMA arm_rc=-2 capture_queued=0\r\n");
  BH_CHECK(!bf::ConsoleGate().armed);
  BH_CHECK(Send("AT+BIRDDMA=1") == "BIRDHOUSE DMA arm_rc=0 capture_queued=0\r\n");
  BH_CHECK(Send("AT+BIRDDMA=1") == "BIRDHOUSE DMA arm_rc=-1 capture_queued=0\r\n");
  bh::RuntimePoll();
  BH_CHECK(bh::RuntimeState() == bh::kRunIdle && bh::RuntimePendingRuns() == 0);
  BH_CHECK(NoPdmActivity());  // arming starts nothing
  BH_CHECK(bf::ConsoleOptical() == bf::kOptArmed);

  BH_CASE("complete gated run: one init, 80000 samples, inference, diagnostics");
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(Has(out, "BIRDHOUSE PDMINIT status=READY audio_rc=0 open_calls=1 register_calls=1 ready_polls=3"));
  BH_CHECK(Has(out, "BIRDHOUSE RUN queued=1 rc=0\r\n"));
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 0);
  BH_CHECK(bf::ConsoleOptical() == bf::kOptCapture);
  out = DriveCapture();
  BH_CHECK(fake_aud::counters().starts == 1 && fake_aud::counters().stops == 1);
  BH_CHECK(Has(out, "source=MIC state=DONE"));
  BH_CHECK(Has(out, "quality=CLEAN"));
  BH_CHECK(Has(out, "samples=80000"));
  BH_CHECK(bh::ModelGetInfo().invoke_count == 1);
  BH_CHECK(bf::ConsoleOptical() == bf::kOptDone);
  out = Send("AT+BIRDDMA?");
  BH_CHECK(Has(out, "result=PASS_SAMPLED_ONLY"));
  BH_CHECK(Count(out, "BIRDHOUSE DMA row=") == 34);
  BH_CHECK(Has(Send("AT+BIRDLAST?"), "source=MIC state=DONE"));
  BH_CHECK(Has(Send("AT+BIRDINFO?"), "pdm=QUARANTINED pdm_open_calls=1"));
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(out == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");
  BH_CHECK(Send("AT+BIRDDMA=1") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 1);

  BH_CASE("late completion after stop is swallowed: no re-arm, still counted");
  {
    const uint32_t vendor = fake_pdm::counters().vendor_rx;
    const uint32_t rearms = fake_aud::counters().rearms;
    const uint32_t late = bh_port_pdm_late_callbacks();
    fake_pdm::DmaInterrupt();
    fake_pdm::DmaInterrupt();
    BH_CHECK(fake_pdm::counters().vendor_rx == vendor);
    BH_CHECK(fake_aud::counters().rearms == rearms);
    BH_CHECK(bh_port_pdm_late_callbacks() == late + 2);
    BH_CHECK(bf::PdmGetReport().suppressed_rx == 2);
  }

  BH_CASE("a late completion inside the observation window is still a FAIL witness");
  FreshBoot();
  {
    ArmedRun();
    bh::RuntimePoll();
    fake_pdm::DmaInterrupt();
    // Stop the transfer, then show that a swallowed interrupt changes the
    // counter the 34-row observation compares.
    const uint32_t before = bh_port_pdm_late_callbacks();
    bh::RuntimeCancel();
    fake_pdm::DmaInterrupt();
    BH_CHECK(bh_port_pdm_late_callbacks() == before + 1);
    BH_CHECK(Has(Send("AT+BIRDLAST?"), "state=FAILED stage=CAPTURE"));
    BH_CHECK(bh::ModelGetInfo().invoke_count == 0);
  }

  BH_CASE("PDM error interrupt: capture fails, vendor reopen never runs, no inference");
  FreshBoot();
  ArmedRun();
  bh::RuntimePoll();
  for (int i = 0; i < 10; ++i) fake_pdm::DmaInterrupt();
  {
    const uint32_t vendor = fake_pdm::counters().vendor_rx;
    fake_pdm::ErrorInterrupt();
    fake_pdm::DmaInterrupt();  // pending completion behind the error
    BH_CHECK(fake_pdm::counters().vendor_rx == vendor);
    BH_CHECK(fake_pdm::counters().vendor_err == 0);
    fake_uart::tx.clear();
    bh::RuntimePoll();
    BH_CHECK(Has(fake_uart::tx, "state=FAILED stage=CAPTURE detail=4 FIFO_OVERFLOW"));
    BH_CHECK(bh::ModelGetInfo().invoke_count == 0);
    BH_CHECK(bh_port_pdm_faulted() && !bf::PdmUsable());
    BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_pdm::counters().enable_writes == 1);
    fake_pdm::ErrorInterrupt();
    BH_CHECK(bf::PdmGetReport().error_events == 2 && fake_pdm::counters().audio_inits == 1);
    BH_CHECK(Has(Send("AT+BIRDRUN=1"), "rc=-1"));
  }

  BH_CASE("replacement open: reviewed order of interrupt setup and enable write");
  FreshBoot();
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmReady);
  {
    const std::vector<std::string>& t = fake_pdm::trace();
    const char* expected[] = {"set_if",         "install 24 rx",   "install 40 err", "install 70 err",
                              "install 71 clip", "enable 70",      "write 8001b000 1"};
    BH_CHECK(t.size() == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < t.size() && i < 7; ++i) BH_CHECK(t[i] == expected[i]);
    const BfPdmRxDev& d = pdm_rx_devs[0];
    BH_CHECK(pdm_rx_handles[0] == &pdm_rx_devs[0]);
    BH_CHECK(d.channel_count == 1 && d.done == 0 && d.started == 0 && d.position == 0 && d.queued == 0);
    BH_CHECK(d.descriptors == pdm_rx_dma_descriptors);
    const uint32_t* w = pdm_rx_dma_descriptors;
    BH_CHECK(w[0] == 0 && w[2] == 0 && w[4] == 0 && w[6] == 0);
    BH_CHECK(w[1] == 0x8001b1c0u && w[5] == 0x8001b1c0u);
    BH_CHECK(w[3] == static_cast<uint32_t>(reinterpret_cast<uintptr_t>(w + 4)));
    BH_CHECK(w[7] == static_cast<uint32_t>(reinterpret_cast<uintptr_t>(w)));
    BH_CHECK(w[8] == 0xEEEEEEEEu);  // only this device's eight words
  }
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmReady);  // idempotent, no second open
  BH_CHECK(bf::PdmGetReport().open_calls == 1 && fake_pdm::counters().audio_inits == 1);

  BH_CASE("ready bit stuck: time limit, vendor close, permanent failure");
  FreshBoot();
  fake_pdm::options().ready_on_read = fake_pdm::kNever;
  fake_pdm::options().tick_step = 1000;
  out = ArmedRun();
  BH_CHECK(Has(out, "BIRDHOUSE PDMINIT status=READY_TIMEOUT audio_rc=2 open_calls=1 register_calls=0"));
  BH_CHECK(Has(out, "RUN queued=0 rc=-5") && Has(out, "refused=pdm_init"));
  BH_CHECK(bf::PdmGetReport().ready_polls == bf::kPdmReadyTickLimit / 1000);
  BH_CHECK(bf::PdmGetReport().ready_ticks >= bf::kPdmReadyTickLimit);
  BH_CHECK(fake_pdm::counters().closes == 1 && pdm_rx_handles[0] == nullptr);
  bh::RuntimePoll();
  BH_CHECK(fake_aud::counters().starts == 0 && bh::ModelGetInfo().invoke_count == 0);
  BH_CHECK(Has(Send("AT+BIRDRUN=1"), "rc=-1"));
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmReadyTimeout && fake_pdm::counters().audio_inits == 1);

  BH_CASE("ready bit stuck with a stopped timer: poll limit");
  FreshBoot();
  fake_pdm::options().ready_on_read = fake_pdm::kNever;
  fake_pdm::options().tick_step = 0;
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmReadyTimeout);
  BH_CHECK(bf::PdmGetReport().ready_polls == bf::kPdmReadyPollLimit);
  BH_CHECK(fake_pdm::counters().ready_reads == bf::kPdmReadyPollLimit);

  BH_CASE("late but in-limit readiness succeeds");
  FreshBoot();
  fake_pdm::options().ready_on_read = 1000;
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmReady && bf::PdmGetReport().ready_polls == 1000);

  BH_CASE("unexpected driver table: nothing is touched");
  for (int field = 0; field < 5; ++field) {
    FreshBoot();
    if (field == 0) pdm_rx_devs[0].base = 0x8001c000u;
    if (field == 1) pdm_rx_devs[0].dma = 5;
    if (field == 2) pdm_rx_devs[0].irq_err = 69;
    if (field == 3) pdm_rx_devs[0].err_isr = pdm_rx0_rx_ISR;
    if (field == 4) pdm_rx_handles[0] = &pdm_rx_devs[0];
    BH_CHECK(bf::PdmInitOnce() == bf::kPdmTableMismatch);
    BH_CHECK(fake_pdm::trace().empty() && fake_pdm::counters().audio_inits == 0);
  }

  BH_CASE("library failure after open closes the driver");
  FreshBoot();
  fake_pdm::options().fail_after_open = true;
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmInitFailed);
  BH_CHECK(fake_pdm::counters().closes == 1 && !bf::PdmUsable());

  BH_CASE("interposition missing: vendor callbacks are not left installed");
  FreshBoot();
  fake_pdm::options().bypass_register_wrapper = true;
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmGuardMissing);
  BH_CHECK(fake_pdm::counters().closes == 1 && pdm_rx_handles[0] == nullptr);
  fake_pdm::ErrorInterrupt();
  BH_CHECK(fake_pdm::counters().vendor_err == 0);

  BH_CASE("error interrupt while waiting for ready: the block is off, bounded failure");
  FreshBoot();
  fake_pdm::options().error_irq_during_open = true;
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmReadyTimeout);
  BH_CHECK(fake_pdm::counters().vendor_err == 0 && fake_pdm::counters().closes == 1);

  BH_CASE("error interrupt right after callback registration");
  FreshBoot();
  fake_pdm::options().error_irq_after_register = true;
  BH_CHECK(bf::PdmInitOnce() == bf::kPdmErrorInterrupt);
  BH_CHECK(fake_pdm::counters().vendor_err == 0 && fake_pdm::counters().closes == 1);
  BH_CHECK(!bf::PdmUsable() && pdm_rx_handles[0] == nullptr);

  BH_CASE("capture without DMA progress: deadline, no inference");
  FreshBoot();
  ArmedRun();
  bh::RuntimePoll();
  BH_CHECK(bh::RuntimeState() == bh::kRunCapturing);
  fake_aud::AdvanceTime(9000000);
  fake_uart::tx.clear();
  bh::RuntimePoll();
  BH_CHECK(Has(fake_uart::tx, "state=FAILED stage=CAPTURE detail=5 TIMEOUT"));
  BH_CHECK(bh::ModelGetInfo().invoke_count == 0 && bh_port_pdm_faulted());

  BH_CASE("partial start failure: quarantine, no retry, late interrupt swallowed");
  FreshBoot();
  ArmedRun();
  fake_aud::faults().fail_start = true;
  fake_uart::tx.clear();
  bh::RuntimePoll();
  BH_CHECK(Has(fake_uart::tx, "state=FAILED stage=PDM_START"));
  BH_CHECK(bh_port_pdm_faulted() && fake_aud::counters().starts == 1);
  {
    const uint32_t vendor = fake_pdm::counters().vendor_rx;
    fake_pdm::DmaInterrupt();
    BH_CHECK(fake_pdm::counters().vendor_rx == vendor);
  }
  BH_CHECK(Has(Send("AT+BIRDRUN=1"), "rc=-1"));

  BH_CASE("stop failure: result fails, no inference");
  FreshBoot();
  ArmedRun();
  fake_aud::faults().fail_stop = true;
  out = DriveCapture();
  BH_CHECK(Has(out, "state=FAILED stage=PDM_STOP"));
  BH_CHECK(bh::ModelGetInfo().invoke_count == 0 && bh_port_pdm_faulted());

  BH_CASE("commands during capture do not start or change anything");
  FreshBoot();
  ArmedRun();
  bh::RuntimePoll();
  BH_CHECK(Send("AT+BIRDSELFTEST") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(Send("AT+BIRDSYNTH=0") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(Send("AT+BIRDDMA=1") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(Send("AT+BIRDDMA?").empty());
  BH_CHECK(Has(Send("AT+BIRDRUN=1"), "rc=-1"));
  BH_CHECK(Has(Send("AT+BIRDPCM=0,4"), "ERROR bad dump range or capture active"));
  BH_CHECK(fake_aud::counters().starts == 1 && fake_pdm::counters().audio_inits == 1);
  BH_CHECK(Has(Send("AT+BIRDSTOP"), "BIRDHOUSE STOP state=FAILED"));
  BH_CHECK(bh_port_pdm_faulted() && bh::ModelGetInfo().invoke_count == 0);

  BH_CASE("full model path without a microphone, through the dispatcher");
  FreshBoot();
  out = Send("AT+BIRDSELFTEST");
  BH_CHECK(Has(out, "BIRDHOUSE SELFTEST summary steps=8 exact=8 close=0 mismatch=0"));
  BH_CHECK(Has(Send("AT+BIRDSELFTEST=8"), "step=8 out_q=116 expected_q=116"));
  BH_CHECK(Has(Send("AT+BIRDSELFTEST=9"), "ERROR self-test step"));
  BH_CHECK(Has(Send("AT+BIRDSYNTH=0"), "source=SYNTH state=DONE decision=NON-BIRD out_q=-100"));
  BH_CHECK(Has(Send("AT+BIRDSYNTH=9"), "ERROR bad synth kind"));
  BH_CHECK(Has(Send("AT+BIRDPCM=0,4"), "DUMP END"));
  BH_CHECK(Has(Send("AT+BIRDFEAT=0,16"), "DUMP END"));
  BH_CHECK(Has(Send("AT+BIRDFEAT=0"), "ERROR bad dump range"));
  BH_CHECK(Has(Send("AT+BIRDPDM?"), "status=NEVER_INITIALIZED"));
  BH_CHECK(NoPdmActivity());

  BH_CASE("optical states are distinct");
  {
    const bf::Optical states[] = {bf::kOptIdle, bf::kOptIdentity, bf::kOptArmed, bf::kOptDone};
    for (int s = 0; s < 4; ++s) {
      int rises = 0;
      bool previous = false;
      for (uint32_t ms = 0; ms < 2000; ++ms) {
        const bool on = bf::LedOn(states[s], ms);
        if (on && !previous) ++rises;
        previous = on;
      }
      BH_CHECK(rises == s + 1);
    }
    int on = 0, fault_rises = 0;
    bool previous = false;
    for (uint32_t ms = 0; ms < 2000; ++ms) {
      if (bf::LedOn(bf::kOptCapture, ms)) ++on;
      const bool f = bf::LedOn(bf::kOptTxFault, ms);
      if (f && !previous) ++fault_rises;
      previous = f;
    }
    BH_CHECK(on == 2000 && fault_rises == 10);
  }

  return bh_test::Finish("boot_first");
}
