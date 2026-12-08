// First real capture from the state the owner reported after the physical
// model-only self-test (2026-12-08): state DONE, seq 8, model ready, eight
// successful invocations, the feature buffer holding the synthetic input of
// step 8, PDM never initialised, capture gate untouched.
//
// The unchanged firmware sources of build BHF1-2bd9272eea95ad35 (boot-first
// console, capture gate, PDM guard, PDM port, runtime, preprocessing, guarded
// model wrapper and the link-time gate with the same four --wrap interpositions
// as model_init.mk) run over a fake UART, a fake audio/DMA library and a fake
// PDM driver. Audio is deterministic synthetic PCM handed to the fake DMA ring.
//
//   make -C firmware/himax_arc/tests -f first_real_capture.mk BUILD=<dir> run-first-real-capture
//
// Host behaviour only. Nothing here is evidence about the microphone, the PDM
// block, real DMA, the board clock or ARC floating-point arithmetic.
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>

#include "firmware/himax_arc/birdhouse/bh_config.h"
#include "firmware/himax_arc/birdhouse/bh_diag.h"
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
#include "firmware/inference/testdata/reference_model_output.h"
#include "firmware/preprocess/audio_preprocess.h"
#include "firmware/preprocess/testdata/reference_input_int8.h"
#include "firmware/preprocess/testdata/reference_pcm_float32.h"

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
  // Time moves on its own only while no DMA is armed, so that the shutdown
  // observation window completes without disturbing capture intervals.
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

const uint32_t kSamples = bh::kTargetSamples;
const uint64_t kSettleFrames = static_cast<uint64_t>(bh::kSettleBlocks) * bh::kFramesPerBlock;
// Values that must never reach the PCM buffer: the settling blocks, the right
// channel, and everything behind the last kept sample.
const int16_t kSettleMarker = 12345;
const int16_t kRightMarker = -1111;
const int16_t kTailMarker = 23130;
// CRC-32 of the synthetic feature buffer the self-test leaves behind (step 8,
// the unmodified reference clip). The board printed the same value.
const uint32_t kStep8FeatureCrc = 0x0605df04u;

int16_t g_stimulus[kSamples];
int8_t g_expected_features[birdhouse::kFeatureElements];
size_t g_longest_line = 0;

int16_t StimulusSource(uint64_t frame, int channel, void*) {
  if (channel != 0) return kRightMarker;
  if (frame < kSettleFrames) return kSettleMarker;
  const uint64_t index = frame - kSettleFrames;
  return index < kSamples ? g_stimulus[index] : kTailMarker;
}

enum StimulusKind {
  kStimNoise = bh::kSynthNoise,
  kStimTones = bh::kSynthTones,
  kStimChirp = bh::kSynthChirpSteps,
  kStimSilence = 100,
  kStimConstant = 101,
  kStimReferenceClip = 102,
};

void FillStimulus(int kind) {
  if (kind == kStimSilence) {
    for (uint32_t i = 0; i < kSamples; ++i) g_stimulus[i] = 0;
  } else if (kind == kStimConstant) {
    for (uint32_t i = 0; i < kSamples; ++i) g_stimulus[i] = 100;
  } else if (kind == kStimReferenceClip) {
    // The frozen float clip rounded to what a 16-bit capture can hold.
    for (uint32_t i = 0; i < kSamples; ++i) {
      long v = std::lround(static_cast<double>(birdhouse::kReferencePcmFloat32[i]) * 32768.0);
      if (v > 32767) v = 32767;
      if (v < -32768) v = -32768;
      g_stimulus[i] = static_cast<int16_t>(v);
    }
  } else if (!bh::SynthFill(kind, g_stimulus, kSamples)) {
    std::abort();
  }
}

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

// Types a line without clearing what the board has printed so far.
void Type(const std::string& bytes) {
  fake_uart::Feed(bytes);
  do {
    bf::ConsolePoll();
  } while (!fake_uart::rx.empty());
}

std::string Send(const std::string& command) {
  fake_uart::tx.clear();
  Type(command + "\r");
  NoteLines(fake_uart::tx);
  return fake_uart::tx;
}

bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

bool StartsWith(const std::string& text, const char* prefix) {
  return text.compare(0, std::strlen(prefix), prefix) == 0;
}

size_t Count(const std::string& text, const char* part) {
  size_t n = 0;
  for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
  return n;
}

size_t Lines(const std::string& text) { return Count(text, "\r\n"); }

// The first line that starts with `prefix`, without its line end; "" if none.
std::string Line(const std::string& text, const char* prefix) {
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find("\r\n", start);
    if (end == std::string::npos) end = text.size();
    if (text.compare(start, std::strlen(prefix), prefix) == 0) return text.substr(start, end - start);
    start = end + 2;
  }
  return std::string();
}

// Value of " key=" in a line; "" if the key is absent.
std::string Field(const std::string& line, const char* key) {
  const std::string needle = std::string(" ") + key + "=";
  const size_t at = line.find(needle);
  if (at == std::string::npos) return std::string();
  const size_t start = at + needle.size();
  const size_t end = line.find(' ', start);
  return line.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

long Number(const std::string& line, const char* key) {
  const std::string value = Field(line, key);
  return value.empty() ? -999999 : std::strtol(value.c_str(), nullptr, 10);
}

uint32_t Hex(const std::string& line, const char* key) {
  return static_cast<uint32_t>(std::strtoul(Field(line, key).c_str(), nullptr, 16));
}

void Transcript(const char* name, const std::string& text) {
  std::printf("TRANSCRIPT %s BEGIN\n", name);
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '\r') std::fputc(text[i], stdout);
  }
  std::printf("TRANSCRIPT %s END bytes=%zu lines=%zu\n", name, text.size(), Lines(text));
}

// Nothing that touches audio hardware has happened.
bool NoPdmActivity() {
  return fake_pdm::trace().empty() && fake_pdm::counters().audio_inits == 0 &&
         fake_pdm::counters().enable_writes == 0 && fake_aud::counters().starts == 0 &&
         bf::PdmGetReport().status == bf::kPdmNeverInitialized &&
         bf::PdmGetReport().open_calls == 0;
}

// Two seconds of the main loop's LED call, through the same interposition as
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
bool LedIs(int rises, int on_ms) {
  const Led led = Measure();
  return led.rises == rises && led.on_ms == on_ms;
}
// Patterns: idle 1 x 80 ms, identity 2, armed 3, attempt over 4, self-test
// passed 5 (all 80 ms blips per 2 s); capture steady; locked 1 s on, 1 s off;
// transmit fault ten 100 ms flashes.
bool LedPassed() { return LedIs(5, 400); }
bool LedArmed() { return LedIs(3, 240); }
bool LedCapture() { return LedIs(1, 2000); }
bool LedAttemptOver() { return LedIs(4, 320); }
bool LedLocked() { return LedIs(1, 1000); }
bool LedTxFault() { return LedIs(10, 1000); }

// What the owner did on 2026-12-08: identity, one self-test, identity.
// Returns the second identity reply.
std::string ReachReviewedState() {
  FreshBoot();
  Send("AT+BIRDINFO?");
  Send("AT+BIRDSELFTEST");
  return Send("AT+BIRDINFO?");
}

// The state the owner reported, as far as it does not depend on the board.
bool IsReviewedState(const std::string& info) {
  const bh::RunResult& last = bh::RuntimeLastResult();
  return Lines(info) == 14 &&
         Has(info, "BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=8\r\n") &&
         Has(info, " ready=1 arena_size=262144 arena_used=") && Has(info, " invokes=8\r\n") &&
         Has(info, "BIRDHOUSE INFO pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 "
                   "features_valid=1\r\n") &&
         Has(info, "BIRDHOUSE INFO guard=model-init kernels=reference stage=READY locked=0 "
                   "selftest=PASS invokes_ok=8\r\n") &&
         Has(info, "BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 "
                   "run_attempted=0 rx_lost=0\r\n") &&
         bh::RuntimeState() == bh::kRunDone && bh::RuntimePendingRuns() == 0 && last.seq == 8 &&
         last.source == bh::kSourceReference && last.state == bh::kRunDone &&
         last.output_q == bh::kSelfTestExpectedQ[8] && last.feature_crc32 == kStep8FeatureCrc &&
         bh::ModelReady() && !mi::ModelLocked() && mi::GateVerdict() == mi::kTestPass &&
         bh::ModelGetInfo().invoke_count == 8 && mi::ModelDiag().invokes_ok == 8 &&
         mi::ModelDiag().inits == 15 && mi::ModelDiag().prepares == 15 &&
         !bf::ConsoleGate().armed && !bf::ConsoleGate().run_attempted &&
         bf::ConsoleGate().identity_served && NoPdmActivity();
}

// The synthetic result of the self-test must not be readable as this run's.
bool NoStaleResult(const std::string& report) {
  const bh::RunResult& last = bh::RuntimeLastResult();
  return last.seq == 9 && last.source == bh::kSourceMicrophone && last.state == bh::kRunFailed &&
         !last.has_decision && !last.is_bird && last.output_q == 0 && last.p_bird_x10000 == 0 &&
         !Has(report, "source=REFERENCE") && !Has(report, "seq=8") && !Has(report, "out_q=") &&
         !Has(report, "decision=") && !Has(report, "0605df04") && !Has(report, "BIRDHOUSE PCM ");
}

struct Drive {
  int stall_after_blocks;      // stop delivering blocks, let the deadline expire
  int error_irq_after_block;   // PDM error interrupt after this block
  int clock_tick_at_block;     // one clock reading is a second late in this block's callback
  int slow_from_block;         // blocks slow_from..slow_to take 96 ms instead of 64 ms
  int slow_to_block;
  int stop_command_at_block;   // AT+BIRDSTOP typed after this block
  int info_command_at_block;   // AT+BIRDINFO? typed after this block
};
const Drive kNominal = {-1, -1, -1, -1, -1, -1, -1};

// Runs the queued capture as the main loop and the DMA interrupt would.
std::string Capture(const Drive& d = kNominal) {
  fake_uart::tx.clear();
  bh::RuntimePoll();  // the pass after the accepted run command starts the transfer
  int block = 0;
  for (int guard = 0; guard < 40000 && bh::RuntimeState() == bh::kRunCapturing; ++guard) {
    if (d.stall_after_blocks >= 0 && block >= d.stall_after_blocks) {
      fake_aud::AdvanceTime(1000000);
    } else {
      ++block;
      if (block == d.clock_tick_at_block) fake_aud::GlitchNextClockRead(1000000);
      fake_aud::SetBlockPeriodUs(block >= d.slow_from_block && block <= d.slow_to_block ? 96000 : 64000);
      fake_pdm::DmaInterrupt();
      if (block == d.error_irq_after_block) fake_pdm::ErrorInterrupt();
      if (block == d.stop_command_at_block) Type("AT+BIRDSTOP\r");
      if (block == d.info_command_at_block) Type("AT+BIRDINFO?\r");
    }
    bh::RuntimePoll();
  }
  NoteLines(fake_uart::tx);
  return fake_uart::tx;
}

// Reviewed state, then the arm and run commands with a stimulus in place.
std::string ArmAndRun(int stimulus) {
  ReachReviewedState();
  FillStimulus(stimulus);
  fake_aud::SetSource(StimulusSource, nullptr);
  Send("AT+BIRDDMA=1");
  return Send("AT+BIRDRUN=1");
}

bool PcmIsTheStimulus() {
  return std::memcmp(bh::RuntimePcm(), g_stimulus, sizeof(g_stimulus)) == 0;
}

// Features computed here from the stimulus, not taken from the runtime.
uint32_t ExpectedFeatureCrc() {
  std::memset(g_expected_features, 0x55, sizeof(g_expected_features));
  if (!birdhouse::PreprocessInt16PcmToInt8ModelInput(g_stimulus, kSamples, g_expected_features,
                                                     sizeof(g_expected_features))) {
    std::abort();
  }
  return bh::Crc32(g_expected_features, sizeof(g_expected_features));
}

bool FeaturesAreFromTheStimulus() {
  const uint32_t crc = ExpectedFeatureCrc();
  return crc == bh::RuntimeLastResult().feature_crc32 &&
         std::memcmp(bh::RuntimeFeatures(), g_expected_features, sizeof(g_expected_features)) == 0;
}

int ThresholdDecision(int out_q) { return out_q >= 45 ? 1 : 0; }

// One line per stimulus for tools/himax/tests/test_first_real_capture.py, which
// rebuilds the same audio by rule (checked by the PCM CRC) and compares the
// features and the output with librosa and the TensorFlow reference kernels.
// With BH_FRC_VECTOR_DIR set, the synthetic features are also written there.
void DumpVector(const char* name, const std::string& report) {
  const std::string result = Line(report, "BIRDHOUSE RESULT ");
  const std::string compute = Line(report, "BIRDHOUSE COMPUTE ");
  std::printf("VECTOR name=%s pcm_crc=%s feature_crc=%s out_q=%ld decision=%s quality=%s\n", name,
              Field(Line(report, "BIRDHOUSE PCM "), "crc").c_str(), Field(compute, "feature_crc").c_str(),
              Number(result, "out_q"), Field(result, "decision").c_str(), Field(result, "quality").c_str());
  const char* dir = std::getenv("BH_FRC_VECTOR_DIR");
  if (dir == nullptr || *dir == '\0') return;
  const std::string path = std::string(dir) + "/" + name + ".features.i8";
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) std::abort();
  if (std::fwrite(bh::RuntimeFeatures(), 1, birdhouse::kFeatureElements, f) !=
      static_cast<size_t>(birdhouse::kFeatureElements)) {
    std::abort();
  }
  std::fclose(f);
}

}  // namespace

int main() {
  std::string out, info, run, report, dma;

  // -------------------------------------------------------------------------
  BH_CASE("the reviewed state: identity, self-test, identity leave what the owner reported");
  info = ReachReviewedState();
  BH_CHECK(IsReviewedState(info));
  BH_CHECK(LedPassed());
  // The feature buffer holds the synthetic input of step 8: the unmodified reference clip.
  BH_CHECK(std::memcmp(bh::RuntimeFeatures(), birdhouse::kReferenceInputInt8,
                       birdhouse::kFeatureElements) == 0);
  BH_CHECK(bh::Crc32(bh::RuntimeFeatures(), birdhouse::kFeatureElements) == kStep8FeatureCrc);
  out = Send("AT+BIRDLAST?");
  BH_CHECK(StartsWith(out, "BIRDHOUSE RESULT seq=8 source=REFERENCE state=DONE de"));
  BH_CHECK(Has(out, "decision=BIRD out_q=116 p_x10000=9531 thr_q=45 quality=N/A\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE COMPUTE seq=8 feature_crc=0605df04 "));
  BH_CHECK(!Has(out, "source=MIC") && !Has(out, "BIRDHOUSE CAPTURE") && !Has(out, "BIRDHOUSE PCM "));
  const size_t arena_used = bh::ModelGetInfo().arena_used;
  const unsigned long head_used = mi::ModelDiag().head_used;
  const unsigned long tail_used = mi::ModelDiag().tail_used;
  BH_CHECK(arena_used != 0 && head_used == 140000);

  // -------------------------------------------------------------------------
  BH_CASE("one capture from the reviewed state: the owner sequence, line by line");
  info = ReachReviewedState();
  FillStimulus(kStimTones);
  fake_aud::SetSource(StimulusSource, nullptr);

  // Step: identity again. It changes nothing and repeats the reviewed reply.
  out = Send("AT+BIRDINFO?");
  BH_CHECK(out == info && IsReviewedState(out) && LedPassed());
  Transcript("identity-before", out);

  // Step: arm. Flags only.
  out = Send("AT+BIRDDMA=1");
  BH_CHECK(out == "BIRDHOUSE DMA arm_rc=0 capture_queued=0\r\n");
  BH_CHECK(NoPdmActivity() && bf::ConsoleGate().armed && !bf::ConsoleGate().run_attempted);
  BH_CHECK(bh::RuntimeLastResult().seq == 8 && bh::RuntimePendingRuns() == 0 && LedArmed());
  Transcript("arm", out);

  // Step: run. The model is already up: no bring-up, no MODEL line, PDM once.
  run = Send("AT+BIRDRUN=1");
  BH_CHECK(Lines(run) == 2);
  BH_CHECK(StartsWith(run, "BIRDHOUSE PDMINIT status=READY audio_rc=0 open_calls=1 register_calls=1 "));
  BH_CHECK(Has(run, " errors=0 suppressed_rx=0\r\nBIRDHOUSE RUN queued=1 rc=0\r\n"));
  BH_CHECK(!Has(run, "BIRDHOUSE MODEL") && !Has(run, "MODELDIAG") && !Has(run, "BIRDHOUSE GATE"));
  BH_CHECK(bf::ConsoleGate().run_attempted && bh::RuntimePendingRuns() == 1);
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 0);
  BH_CHECK(bh::RuntimeLastResult().seq == 8);  // the sequence number moves when the capture starts
  BH_CHECK(LedCapture());
  Transcript("run", run);

  report = Capture();
  Transcript("report", report);
  BH_CHECK(Lines(report) == 6);
  const std::string result = Line(report, "BIRDHOUSE RESULT ");
  const std::string capture = Line(report, "BIRDHOUSE CAPTURE ");
  const std::string timing = Line(report, "BIRDHOUSE TIMING ");
  const std::string channels = Line(report, "BIRDHOUSE CHANNELS ");
  const std::string pcm = Line(report, "BIRDHOUSE PCM ");
  const std::string compute = Line(report, "BIRDHOUSE COMPUTE ");
  BH_CHECK(StartsWith(report, result.c_str()));  // RESULT is the first line
  BH_CHECK(report.rfind("BIRDHOUSE ") == report.rfind("BIRDHOUSE COMPUTE "));  // COMPUTE is the last
  BH_CHECK(Count(report, " seq=9 ") == 6 && !Has(report, "seq=8"));
  BH_CHECK(StartsWith(result, "BIRDHOUSE RESULT seq=9 source=MIC state=DONE decision="));
  BH_CHECK(Field(result, "thr_q") == "45" && Field(result, "quality") == "CLEAN");
  BH_CHECK(capture == "BIRDHOUSE CAPTURE seq=9 samples=80000 callbacks=41 blocks=82 settle=2 used=79 "
                      "late=1 inactive=0 per_cb=2..2 fifo=0");
  BH_CHECK(timing == "BIRDHOUSE TIMING seq=9 intervals=40 min_us=128000 max_us=128000 nominal_us=128000 "
                     "anomalies=0 clock_steps=0 span_us=5120000 nominal_span_us=5120000");
  BH_CHECK(Number(channels, "mean_abs_right") == 1111);  // the right channel is measured, not kept
  BH_CHECK(Number(compute, "capture_us") == 82 * 64000);

  // The audio is the stimulus: no settling block, no right channel, no tail.
  BH_CHECK(PcmIsTheStimulus());
  BH_CHECK(Hex(pcm, "crc") == bh::Crc32(g_stimulus, sizeof(g_stimulus)));
  // The features are new and come from that audio, not from the self-test.
  BH_CHECK(FeaturesAreFromTheStimulus());
  BH_CHECK(Hex(compute, "feature_crc") == bh::RuntimeLastResult().feature_crc32);
  BH_CHECK(Hex(compute, "feature_crc") != kStep8FeatureCrc && Hex(compute, "feature_crc") != 0);
  BH_CHECK(std::memcmp(bh::RuntimeFeatures(), birdhouse::kReferenceInputInt8,
                       birdhouse::kFeatureElements) != 0);
  // One more invocation on the model that was already up.
  BH_CHECK(bh::ModelGetInfo().invoke_count == 9 && mi::ModelDiag().invokes_ok == 9);
  BH_CHECK(mi::ModelDiag().inits == 15 && mi::ModelDiag().prepares == 15);
  BH_CHECK(bh::ModelGetInfo().arena_used == arena_used && mi::ModelDiag().head_used == head_used &&
           mi::ModelDiag().tail_used == tail_used);
  BH_CHECK(Number(compute, "arena_used") == static_cast<long>(arena_used));
  BH_CHECK(mi::GateVerdict() == mi::kTestPass && !mi::ModelLocked());
  // Result semantics.
  const int tones_q = static_cast<int>(Number(result, "out_q"));
  BH_CHECK(tones_q == bh::RuntimeLastResult().output_q && tones_q >= -128 && tones_q <= 127);
  BH_CHECK(Number(result, "p_x10000") == (tones_q + 128) * 10000 / 256);
  BH_CHECK(Field(result, "decision") == (ThresholdDecision(tones_q) ? "BIRD" : "NON-BIRD"));
  // One PDM initialisation, one start, one stop.
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 1 &&
           fake_aud::counters().stops == 1 && fake_pdm::counters().closes == 0);
  BH_CHECK(bh_port_pdm_faulted() && bh::RuntimeState() == bh::kRunDone && bh::RuntimePendingRuns() == 0);
  BH_CHECK(LedAttemptOver());
  DumpVector("tones", report);

  // Step: stored shutdown observation.
  dma = Send("AT+BIRDDMA?");
  Transcript("dma", dma);
  BH_CHECK(Lines(dma) == 36 && Count(dma, "BIRDHOUSE DMA row=") == 34);
  BH_CHECK(StartsWith(dma, "BIRDHOUSE DMA armed=1 finished=1 result=PASS_SAMPLED_ONLY window=1 clock_bad=0 "
                              "budget=0 gap_us="));
  BH_CHECK(Has(dma, " stop_rc=0 post_enable=0 during_enable=0\r\n"));
  BH_CHECK(Has(dma, "BIRDHOUSE DMA enabled=UNOBSERVABLE cpu_irq_pending=UNOBSERVABLE bus_drain=UNOBSERVABLE "
                    "same_value_writes=UNOBSERVABLE full_quiescence=UNOBSERVABLE\r\n"));
  BH_CHECK(Has(dma, "BIRDHOUSE DMA row=0 phase=0 us=0 ") && Has(dma, "BIRDHOUSE DMA row=1 phase=1 us=0 "));
  BH_CHECK(Count(dma, " phase=2 ") == 32 && Has(dma, "BIRDHOUSE DMA row=33 phase=2 us=512"));
  BH_CHECK(fake_aud::counters().stops == 1);  // the query reads stored records only

  // Step: identity afterwards.
  out = Send("AT+BIRDINFO?");
  Transcript("identity-after", out);
  BH_CHECK(Lines(out) == 14);
  BH_CHECK(Has(out, "BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=9\r\n"));
  BH_CHECK(Has(out, " ready=1 arena_size=262144 arena_used=") && Has(out, " invokes=9\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE INFO pdm_faulted=1 detached_callbacks=0 pcm_valid_samples=80000 "
                    "features_valid=1\r\n"));
  // "selftest=PASS" is this boot's latch from before the capture, not a new test.
  BH_CHECK(Has(out, "BIRDHOUSE INFO guard=model-init kernels=reference stage=READY locked=0 "
                    "selftest=PASS invokes_ok=9\r\n"));
  BH_CHECK(Has(out, "BIRDHOUSE INFO pdm=QUARANTINED pdm_open_calls=1 capture=GATED armed=1 "
                    "run_attempted=1 rx_lost=0\r\n"));
  BH_CHECK(LedAttemptOver());
  BH_CHECK(bf::TxTruncatedLines() == 0 && !bf::TxFaulted());

  // -------------------------------------------------------------------------
  BH_CASE("after the capture: permanent quarantine, no retry, nothing starts by itself");
  out = Send("AT+BIRDRUN=1");
  BH_CHECK(out == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");
  BH_CHECK(Send("AT+BIRDRUN") == out);
  BH_CHECK(Send("AT+BIRDDMA=1") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(Send("AT+BIRDSELFTEST") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(Send("AT+BIRDSELFTEST=8") == "BIRDHOUSE ERROR busy\r\n");
  BH_CHECK(Send("AT+BIRDSYNTH=2") == "BIRDHOUSE ERROR busy\r\n");
  fake_uart::tx.clear();
  for (int i = 0; i < 2000; ++i) {
    bh::RuntimePoll();
    fake_pdm::DmaInterrupt();  // a late interrupt is swallowed by the guard
  }
  BH_CHECK(fake_uart::tx.empty());
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 1 &&
           fake_aud::counters().stops == 1 && bf::PdmGetReport().open_calls == 1);
  BH_CHECK(bh::RuntimeLastResult().seq == 9 && bh::ModelGetInfo().invoke_count == 9);
  BH_CHECK(PcmIsTheStimulus() && FeaturesAreFromTheStimulus());
  BH_CHECK(Has(Send("AT+BIRDLAST?"), "BIRDHOUSE RESULT seq=9 source=MIC state=DONE "));

  // -------------------------------------------------------------------------
  BH_CASE("commands outside the plan are not harmless after a capture");
  // A stop command makes a second vendor stop call on the quarantined block.
  BH_CHECK(Has(Send("AT+BIRDSTOP"), "BIRDHOUSE STOP retry_rc=0 faulted=1\r\n"));
  BH_CHECK(fake_aud::counters().stops == 2);
  // The dump commands print the stored audio and features as text.
  out = Send("AT+BIRDPCM=0,8");
  BH_CHECK(Has(out, "BIRDHOUSE DUMP BEGIN what=pcm_s16le seq=9 offset=0 count=8 bytes=16 "));
  out = Send("AT+BIRDFEAT=0,8");
  BH_CHECK(Has(out, "BIRDHOUSE DUMP BEGIN what=features_s8 seq=9 offset=0 count=8 bytes=8 "));

  // -------------------------------------------------------------------------
  BH_CASE("a state other than the reviewed one shows in the identity reply");
  ReachReviewedState();
  Send("AT+BIRDSELFTEST");  // a second self-test: not the reviewed state
  out = Send("AT+BIRDINFO?");
  BH_CHECK(!IsReviewedState(out) && Has(out, "seq=16\r\n") && Has(out, "invokes=16\r\n"));
  ReachReviewedState();
  Send("AT+BIRDSYNTH=2");  // a synthetic pipeline run leaves synthetic PCM marked valid
  out = Send("AT+BIRDINFO?");
  BH_CHECK(!IsReviewedState(out) && Has(out, "state=DONE pending=0 seq=9\r\n"));
  BH_CHECK(Has(out, "pcm_valid_samples=80000 features_valid=1\r\n") && Has(out, "invokes=9\r\n"));
  BH_CHECK(Has(out, "pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0"));
  BH_CHECK(Has(Send("AT+BIRDLAST?"), "BIRDHOUSE RESULT seq=9 source=SYNTH state=DONE "));
  FreshBoot();  // a restart: nothing of the self-test is left
  out = Send("AT+BIRDINFO?");
  BH_CHECK(!IsReviewedState(out) && Has(out, "state=IDLE pending=0 seq=0\r\n"));
  BH_CHECK(Has(out, "stage=NOT_RUN locked=0 selftest=NOT_RUN invokes_ok=0\r\n") && LedIs(2, 160));

  // -------------------------------------------------------------------------
  BH_CASE("gate refusals from the reviewed state start nothing and spend nothing");
  ReachReviewedState();
  out = Send("AT+BIRDRUN=1");  // not armed
  BH_CHECK(out == "BIRDHOUSE RUN queued=0 rc=-4\r\nBIRDHOUSE GATE refused=arm_required\r\n");
  BH_CHECK(IsReviewedState(Send("AT+BIRDINFO?")));
  BH_CHECK(Send("AT+BIRDRUN\x01=1") == "BIRDHOUSE ERROR line=invalid\r\n");
  BH_CHECK(Send("AT+BIRDRUN=2") == "BIRDHOUSE ERROR bad run count\r\n");
  BH_CHECK(Send("at+birdrun=1") == "BIRDHOUSE ERROR unknown_command\r\n");
  BH_CHECK(IsReviewedState(Send("AT+BIRDINFO?")));
  // A line that ends with a line feed only is not a command; it joins the next one.
  fake_uart::tx.clear();
  Type("AT+BIRDDMA=1\n");
  BH_CHECK(fake_uart::tx.empty() && !bf::ConsoleGate().armed);
  // The joined line is "AT+BIRDDMA=1AT+BIRDRUN=1": a bad arm request. Nothing is armed or run.
  BH_CHECK(Send("AT+BIRDRUN=1") == "BIRDHOUSE DMA arm_rc=-2 capture_queued=0\r\n");
  BH_CHECK(!bf::ConsoleGate().armed && !bf::ConsoleGate().run_attempted);
  BH_CHECK(IsReviewedState(Send("AT+BIRDINFO?")));
  // Carriage return then line feed is one command: the line feed is skipped.
  fake_uart::tx.clear();
  Type("AT+BIRDDMA=1\r\n");
  BH_CHECK(fake_uart::tx == "BIRDHOUSE DMA arm_rc=0 capture_queued=0\r\n" && NoPdmActivity());

  BH_CASE("transmit fault before the run: refused, nothing started, fault pattern");
  ReachReviewedState();
  Send("AT+BIRDDMA=1");
  fake_uart::mode = 2;
  Send("AT+NOPE");
  BH_CHECK(bf::TxFaulted());
  fake_uart::mode = 0;
  BH_CHECK(Send("AT+BIRDRUN=1").empty());
  bh::RuntimePoll();
  BH_CHECK(!bf::ConsoleGate().run_attempted && NoPdmActivity() && bh::RuntimeLastResult().seq == 8);
  BH_CHECK(LedTxFault());

  // -------------------------------------------------------------------------
  BH_CASE("PDM initialisation refused: no capture, attempt spent, the old result keeps its label");
  ReachReviewedState();
  Send("AT+BIRDDMA=1");
  fake_pdm::options().ready_on_read = fake_pdm::kNever;
  run = Send("AT+BIRDRUN=1");
  Transcript("refused-pdm-init", run);
  BH_CHECK(Lines(run) == 3);
  BH_CHECK(StartsWith(run, "BIRDHOUSE PDMINIT status=READY_TIMEOUT a"));
  BH_CHECK(Has(run, "BIRDHOUSE RUN queued=0 rc=-5\r\nBIRDHOUSE GATE refused=pdm_init\r\n"));
  BH_CHECK(!Has(run, "BIRDHOUSE RESULT") && !Has(run, "BIRDHOUSE MODEL"));
  report = Capture();
  BH_CHECK(report.empty() && fake_aud::counters().starts == 0);
  BH_CHECK(bf::ConsoleGate().run_attempted && LedAttemptOver());
  // No capture was started, so there is no result with sequence number 9. What
  // the board still holds is the self-test result, and it says so.
  out = Send("AT+BIRDLAST?");
  BH_CHECK(Has(out, "BIRDHOUSE RESULT seq=8 source=REFERENCE state=DONE ") && !Has(out, "source=MIC"));
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "state=DONE pending=0 seq=8\r\n") && Has(out, "invokes=8\r\n"));
  BH_CHECK(Has(out, "pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 features_valid=1\r\n"));
  BH_CHECK(Has(out, "pdm=READY_TIMEOUT pdm_open_calls=1 capture=GATED armed=1 run_attempted=1 "));
  BH_CHECK(Send("AT+BIRDRUN=1") == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 0);

  // -------------------------------------------------------------------------
  BH_CASE("start failures: reported with seq 9, no stale result, no retry");
  run = ArmAndRun(kStimTones);
  fake_aud::faults().fail_register = true;
  report = Capture();
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=PDM_START detail=-2 \r\n"));
  BH_CHECK(Lines(report) == 5 && NoStaleResult(report));
  BH_CHECK(Has(report, "BIRDHOUSE CAPTURE seq=9 samples=0 callbacks=0 ") &&
           Has(report, "BIRDHOUSE COMPUTE seq=9 feature_crc=00000000 capture_us=0 preprocess_us=0 invoke_us=0 "));
  BH_CHECK(fake_aud::counters().starts == 0 && !bh_port_pdm_faulted());
  // Not quarantined by the port, but the gate has spent the attempt.
  BH_CHECK(Send("AT+BIRDRUN=1") == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");
  BH_CHECK(fake_aud::counters().starts == 0 && bh::ModelGetInfo().invoke_count == 8 && LedAttemptOver());

  run = ArmAndRun(kStimTones);
  fake_aud::faults().fail_start = true;
  report = Capture();
  Transcript("failed-pdm-start", report);
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=PDM_START detail=-3 \r\n"));
  BH_CHECK(Lines(report) == 5 && NoStaleResult(report));
  BH_CHECK(fake_aud::counters().starts == 1 && fake_aud::counters().stops == 1 && bh_port_pdm_faulted());
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "state=FAILED pending=0 seq=9\r\n") && Has(out, "invokes=8\r\n"));
  BH_CHECK(Has(out, "pdm_faulted=1 detached_callbacks=0 pcm_valid_samples=0 features_valid=0\r\n"));
  BH_CHECK(Has(out, "stage=READY locked=0 selftest=PASS invokes_ok=8\r\n"));
  BH_CHECK(Has(out, "pdm=QUARANTINED pdm_open_calls=1 capture=GATED armed=1 run_attempted=1 "));
  BH_CHECK(Send("AT+BIRDRUN=1") == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");
  BH_CHECK(fake_aud::counters().starts == 1 && LedAttemptOver());

  // -------------------------------------------------------------------------
  BH_CASE("no audio arrives: deadline, reported failure, no inference, no stale result");
  run = ArmAndRun(kStimTones);
  fake_aud::faults().start_without_progress = true;
  report = Capture();
  Transcript("failed-timeout", report);
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=CAPTURE detail=5 TIMEOUT\r\n"));
  BH_CHECK(Lines(report) == 5 && NoStaleResult(report));
  BH_CHECK(Has(report, "BIRDHOUSE CAPTURE seq=9 samples=0 callbacks=0 blocks=0 "));
  const std::string timeout_compute = Line(report, "BIRDHOUSE COMPUTE ");
  BH_CHECK(Hex(timeout_compute, "feature_crc") == 0 && Number(timeout_compute, "invoke_us") == 0);
  BH_CHECK(Number(timeout_compute, "capture_us") > 8000000 && Number(timeout_compute, "capture_us") < 8100000);
  BH_CHECK(bh::ModelGetInfo().invoke_count == 8 && mi::ModelDiag().invokes_ok == 8);
  BH_CHECK(fake_aud::counters().stops == 1 && bh_port_pdm_faulted() && LedAttemptOver());
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "state=FAILED pending=0 seq=9\r\n"));
  BH_CHECK(Has(out, "pcm_valid_samples=0 features_valid=0\r\n"));
  out = Send("AT+BIRDFEAT=0,8");  // the leftover synthetic bytes are not offered as features
  BH_CHECK(out == "BIRDHOUSE ERROR bad dump range or capture active\r\n");
  BH_CHECK(Send("AT+BIRDRUN=1") == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");

  BH_CASE("audio stops part way: deadline, partial count reported, no inference");
  run = ArmAndRun(kStimTones);
  {
    Drive d = kNominal;
    d.stall_after_blocks = 20;
    report = Capture(d);
  }
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=CAPTURE detail=5 TIMEOUT\r\n"));
  BH_CHECK(Lines(report) == 5 && NoStaleResult(report));
  BH_CHECK(Has(report, "BIRDHOUSE CAPTURE seq=9 samples=18432 callbacks=10 blocks=20 settle=2 used=18 late=0 "));
  BH_CHECK(Has(report, " span_us=4294967295 "));  // not a duration: the capture never completed
  BH_CHECK(bh::ModelGetInfo().invoke_count == 8);
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "state=FAILED pending=0 seq=9\r\n"));
  BH_CHECK(Has(out, "pcm_valid_samples=18432 features_valid=0\r\n"));

  BH_CASE("PDM error interrupt during the capture: failed, no inference");
  run = ArmAndRun(kStimTones);
  {
    Drive d = kNominal;
    d.error_irq_after_block = 20;
    report = Capture(d);
  }
  Transcript("failed-error-interrupt", report);
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=CAPTURE detail=4 FIFO_OVERFLOW\r\n"));
  BH_CHECK(Lines(report) == 5 && NoStaleResult(report) && Has(report, " fifo=1\r\n"));
  BH_CHECK(bh::ModelGetInfo().invoke_count == 8 && fake_pdm::counters().vendor_err == 0);
  BH_CHECK(fake_pdm::counters().audio_inits == 1 && fake_aud::counters().starts == 1);  // no reopen
  BH_CHECK(Has(Send("AT+BIRDINFO?"), "features_valid=0\r\n"));

  BH_CASE("vendor stop reports an error: 80000 samples held, no features, no inference");
  run = ArmAndRun(kStimTones);
  fake_aud::faults().fail_stop = true;
  report = Capture();
  Transcript("failed-pdm-stop", report);
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=PDM_STOP detail=-2 \r\n"));
  BH_CHECK(Lines(report) == 5 && NoStaleResult(report));
  BH_CHECK(Has(report, "BIRDHOUSE CAPTURE seq=9 samples=80000 callbacks=41 "));
  BH_CHECK(Hex(Line(report, "BIRDHOUSE COMPUTE "), "feature_crc") == 0);
  BH_CHECK(bh::ModelGetInfo().invoke_count == 8);
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "state=FAILED pending=0 seq=9\r\n"));
  BH_CHECK(Has(out, "pcm_valid_samples=80000 features_valid=0\r\n"));
  // The stand-in transfer keeps running after the failed stop call: the first
  // row after the call shows it busy, which is a FAIL whatever else is seen.
  dma = Send("AT+BIRDDMA?");
  BH_CHECK(StartsWith(dma, "BIRDHOUSE DMA armed=1 finished=1 result=FAIL ") && Has(dma, " stop_rc=-2 "));
  BH_CHECK(Has(dma, "BIRDHOUSE DMA row=1 phase=1 us=0 valid=15 busy=1 "));

  BH_CASE("a command typed during the capture is executed: a stop cancels the one attempt");
  run = ArmAndRun(kStimTones);
  {
    Drive d = kNominal;
    d.stop_command_at_block = 30;
    report = Capture(d);
  }
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=CAPTURE detail=8 CANCELLED\r\n"));
  BH_CHECK(Has(report, "BIRDHOUSE STOP state=FAILED\r\n") && NoStaleResult(report));
  BH_CHECK(bh::ModelGetInfo().invoke_count == 8);
  BH_CHECK(Send("AT+BIRDRUN=1") == "BIRDHOUSE RUN queued=0 rc=-1\r\nBIRDHOUSE GATE refused=run_already_used\r\n");
  // An identity request is answered in the middle of the transfer.
  run = ArmAndRun(kStimTones);
  {
    Drive d = kNominal;
    d.info_command_at_block = 30;
    report = Capture(d);
  }
  BH_CHECK(Has(report, "state=CAPTURING pending=0 seq=9\r\n") && Has(report, "source=MIC state=DONE "));

  // -------------------------------------------------------------------------
  BH_CASE("kernel error in this invocation: fresh features, no output, model locked, lock pattern");
  run = ArmAndRun(kStimTones);
  mi::ModelTestFailNode(2, 6);
  report = Capture();
  Transcript("failed-invoke", report);
  BH_CHECK(Lines(report) == 8);
  BH_CHECK(StartsWith(report, "BIRDHOUSE MODELDIAG stage=INVOKE status=OK locked=1"));
  BH_CHECK(Has(report, "BIRDHOUSE MODELDIAG invoke fail_node=6 fail_op=CONV_2D fail_opver=3 fail_status=1 "
                       "invokes_ok=8\r\n"));
  BH_CHECK(Has(report, "BIRDHOUSE RESULT seq=9 source=MIC state=FAILED stage=INVOKE detail=10 INVOKE_FAILED\r\n"));
  BH_CHECK(NoStaleResult(report));
  BH_CHECK(Has(report, "BIRDHOUSE CAPTURE seq=9 samples=80000 "));
  BH_CHECK(PcmIsTheStimulus() && FeaturesAreFromTheStimulus());
  BH_CHECK(Hex(Line(report, "BIRDHOUSE COMPUTE "), "feature_crc") == bh::RuntimeLastResult().feature_crc32);
  BH_CHECK(mi::ModelLocked() && !bh::ModelReady() && mi::GateVerdict() == mi::kTestLocked);
  BH_CHECK(bh::ModelGetInfo().invoke_count == 8 && mi::ModelDiag().invokes_ok == 8);
  BH_CHECK(LedLocked());  // not the four blips of a finished attempt
  out = Send("AT+BIRDINFO?");
  BH_CHECK(Has(out, "state=FAILED pending=0 seq=9\r\n") && Has(out, " ready=0 "));
  BH_CHECK(Has(out, "pcm_valid_samples=80000 features_valid=1\r\n"));
  BH_CHECK(Has(out, "stage=INVOKE locked=1 selftest=LOCKED invokes_ok=8\r\n"));

  // -------------------------------------------------------------------------
  BH_CASE("irregular timing: the run completes, the decision is withheld");
  run = ArmAndRun(kStimTones);
  {
    Drive d = kNominal;
    d.clock_tick_at_block = 20;
    report = Capture(d);
  }
  Transcript("withheld-clock", report);
  {
    const std::string r = Line(report, "BIRDHOUSE RESULT ");
    BH_CHECK(StartsWith(r, "BIRDHOUSE RESULT seq=9 source=MIC state=DONE decision=NONE "));
    BH_CHECK(Field(r, "quality") == "CLOCK" && Number(r, "out_q") == tones_q);
    BH_CHECK(Has(report, " clock_steps=2 ") && Has(report, "samples=80000 "));
    BH_CHECK(Lines(report) == 6 && bh::ModelGetInfo().invoke_count == 9 && !bh::RuntimeLastResult().has_decision);
    BH_CHECK(PcmIsTheStimulus() && FeaturesAreFromTheStimulus() && LedAttemptOver());
  }
  run = ArmAndRun(kStimTones);
  {
    Drive d = kNominal;
    d.slow_from_block = 21;
    d.slow_to_block = 22;
    report = Capture(d);
  }
  {
    const std::string r = Line(report, "BIRDHOUSE RESULT ");
    BH_CHECK(StartsWith(r, "BIRDHOUSE RESULT seq=9 source=MIC state=DONE decision=NONE "));
    BH_CHECK(Field(r, "quality") == "SUSPECT" && Number(r, "out_q") == tones_q);
    BH_CHECK(Has(report, " max_us=192000 ") && bh::ModelGetInfo().invoke_count == 9);
  }

  // -------------------------------------------------------------------------
  BH_CASE("decision and threshold: 44 is NON-BIRD, 45 is BIRD, the number is (q + 128) / 256");
  for (int target = 44; target <= 45; ++target) {
    run = ArmAndRun(kStimTones);
    mi::ModelTestSkewOutput(target - tones_q);  // after the self-test; shifts this invocation only
    report = Capture();
    const std::string r = Line(report, "BIRDHOUSE RESULT ");
    BH_CHECK(Number(r, "out_q") == target && Field(r, "thr_q") == "45" && Field(r, "quality") == "CLEAN");
    BH_CHECK(Field(r, "decision") == (target >= 45 ? "BIRD" : "NON-BIRD"));
    BH_CHECK(Number(r, "p_x10000") == (target == 44 ? 6718 : 6757));
    BH_CHECK(bh::RuntimeLastResult().is_bird == (target >= 45));
  }
  BH_CHECK(bh::ModelBirdThresholdQ() == 45);

  // -------------------------------------------------------------------------
  BH_CASE("each stimulus gives its own audio, features and result; the synthetic path agrees");
  const int kinds[] = {kStimNoise, kStimTones, kStimChirp};
  const char* const names[] = {"noise", "tones", "chirp"};
  uint32_t seen_crc[3] = {0, 0, 0};
  for (int k = 0; k < 3; ++k) {
    // Reference: the firmware's own microphone-free pipeline on the same integer signal.
    ReachReviewedState();
    char command[24];
    std::snprintf(command, sizeof(command), "AT+BIRDSYNTH=%d", kinds[k]);
    out = Send(command);
    const std::string synth_result = Line(out, "BIRDHOUSE RESULT ");
    const std::string synth_pcm = Line(out, "BIRDHOUSE PCM ");
    const std::string synth_compute = Line(out, "BIRDHOUSE COMPUTE ");
    BH_CHECK(Has(synth_result, "seq=9 source=SYNTH state=DONE "));

    run = ArmAndRun(kinds[k]);
    report = Capture();
    const std::string r = Line(report, "BIRDHOUSE RESULT ");
    const std::string p = Line(report, "BIRDHOUSE PCM ");
    const std::string c = Line(report, "BIRDHOUSE COMPUTE ");
    BH_CHECK(Has(r, "seq=9 source=MIC state=DONE ") && Field(r, "quality") == "CLEAN");
    BH_CHECK(PcmIsTheStimulus() && FeaturesAreFromTheStimulus());
    BH_CHECK(Field(p, "crc") == Field(synth_pcm, "crc") && !Field(p, "crc").empty());
    BH_CHECK(Field(p, "rms") == Field(synth_pcm, "rms") && Field(p, "min") == Field(synth_pcm, "min"));
    BH_CHECK(Field(c, "feature_crc") == Field(synth_compute, "feature_crc"));
    BH_CHECK(Field(r, "out_q") == Field(synth_result, "out_q"));
    BH_CHECK(Field(r, "decision") == Field(synth_result, "decision"));
    seen_crc[k] = Hex(c, "feature_crc");
    BH_CHECK(seen_crc[k] != kStep8FeatureCrc && seen_crc[k] != 0);
    if (kinds[k] != kStimTones) DumpVector(names[k], report);
  }
  BH_CHECK(seen_crc[0] != seen_crc[1] && seen_crc[1] != seen_crc[2] && seen_crc[0] != seen_crc[2]);

  // -------------------------------------------------------------------------
  BH_CASE("the frozen reference clip through the capture path, against the frozen reference input");
  run = ArmAndRun(kStimReferenceClip);
  report = Capture();
  {
    const std::string r = Line(report, "BIRDHOUSE RESULT ");
    BH_CHECK(Has(r, "seq=9 source=MIC state=DONE ") && PcmIsTheStimulus() && FeaturesAreFromTheStimulus());
    int different = 0, max_abs = 0, within_two = 0;
    long sum_abs = 0;
    for (int i = 0; i < birdhouse::kFeatureElements; ++i) {
      const int diff = static_cast<int>(bh::RuntimeFeatures()[i]) - birdhouse::kReferenceInputInt8[i];
      const int abs = diff < 0 ? -diff : diff;
      if (abs != 0) ++different;
      if (abs <= 2) ++within_two;
      if (abs > max_abs) max_abs = abs;
      sum_abs += abs;
    }
    // The frozen acceptance rule of firmware/preprocess/testdata/preprocess_parity_report.txt,
    // unchanged: mean absolute difference <= 2 and at least 95 % within 2. The
    // exact figures are printed; rounding the float clip to 16 bits is the only
    // difference between the two inputs.
    BH_CHECK(sum_abs <= 2L * birdhouse::kFeatureElements);
    BH_CHECK(within_two * 100L >= 95L * birdhouse::kFeatureElements);
    const int q = static_cast<int>(Number(r, "out_q"));
    std::printf("REFERENCE_CLIP elements=%d mismatches=%d max_abs_diff=%d sum_abs_diff=%ld within_two=%d "
                "out_q=%d frozen_out_q=%d decision=%s\n",
                birdhouse::kFeatureElements, different, max_abs, sum_abs, within_two, q,
                static_cast<int>(birdhouse::kReferenceModelOutputInt8), Field(r, "decision").c_str());
    DumpVector("reference_clip_int16", report);
  }

  // -------------------------------------------------------------------------
  BH_CASE("a constant signal completes the path and says nothing about the microphone");
  run = ArmAndRun(kStimSilence);
  report = Capture();
  Transcript("degenerate-silence", report);
  {
    const std::string r = Line(report, "BIRDHOUSE RESULT ");
    const std::string p = Line(report, "BIRDHOUSE PCM ");
    const std::string c = Line(report, "BIRDHOUSE COMPUTE ");
    BH_CHECK(Has(r, "seq=9 source=MIC state=DONE ") && Field(r, "quality") == "CLEAN");
    BH_CHECK(Number(p, "min") == 0 && Number(p, "max") == 0 && Number(p, "rms") == 0);
    BH_CHECK(Number(p, "zeros") == 80000 && Number(p, "zero_run") == 80000);
    // Digital silence gives one value everywhere: the lowest representable feature.
    bool all_lowest = true;
    for (int i = 0; i < birdhouse::kFeatureElements; ++i) all_lowest = all_lowest && bh::RuntimeFeatures()[i] == -128;
    BH_CHECK(all_lowest && Hex(c, "feature_crc") != kStep8FeatureCrc);
    std::printf("SILENCE pcm_crc=%s feature_crc=%s out_q=%ld decision=%s\n", Field(p, "crc").c_str(),
                Field(c, "feature_crc").c_str(), Number(r, "out_q"), Field(r, "decision").c_str());
    DumpVector("silence", report);
  }
  run = ArmAndRun(kStimConstant);
  report = Capture();
  {
    const std::string r = Line(report, "BIRDHOUSE RESULT ");
    const std::string p = Line(report, "BIRDHOUSE PCM ");
    BH_CHECK(Has(r, "seq=9 source=MIC state=DONE ") && Number(p, "min") == 100 && Number(p, "max") == 100);
    BH_CHECK(Number(Line(report, "BIRDHOUSE CHANNELS "), "mean_abs_left") == 100);
    DumpVector("constant_100", report);
  }

  // -------------------------------------------------------------------------
  BH_CASE("every line fits the transport");
  std::printf("  longest_line=%zu limit=%d\n", g_longest_line, static_cast<int>(bf::kTxLineBytes) - 1);
  BH_CHECK(g_longest_line != 0 && g_longest_line < static_cast<size_t>(bf::kTxLineBytes) - 1);

  std::printf("RESULT {\"longest_line\":%zu,\"tones_out_q\":%d}\n", g_longest_line, tones_q);
  return bh_test::Finish("first_real_capture");
}
