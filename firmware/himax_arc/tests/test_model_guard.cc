// Guarded model wrapper and first-party reference kernels of the model-init
// recovery profile (model_init/mi_model.cc, mi_kernels.cc) on the vendor TFLite
// Micro tree.
//
//   make PROFILE=modelfix run-modelfix                   host kernel selection
//   make PROFILE=modelfix BACKEND=arcmock run-modelfix   the board's kernel selection
//                                                        (ARC MLI variants compiled in,
//                                                        libmli replaced by mock_mli.cc)
//
// In both builds the profile itself must behave identically: the reference
// arithmetic, bit-exact against the frozen expectations, and no MLI call.
//
// The "vendor kernels" cases are host analysis of the SDK's own kernels under
// the guard. With BACKEND=arcmock they execute the vendor Prepare that fails on
// the board and, in a what-if with that leak handed back, the vendor slicing
// code. The arithmetic below the MLI interface is the stand-in's: evidence
// about the vendor glue, not about libmli or the ARC core.
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "edge-impulse-sdk/tensorflow/lite/schema/schema_generated.h"
#include "edge-impulse-sdk/tensorflow/lite/schema/schema_generated_full.h"
#include "edge-impulse-sdk/tensorflow/lite/schema/schema_utils.h"
#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/himax_arc/birdhouse/bh_selftest_expected.h"
#include "firmware/himax_arc/model_init/mi_model.h"
#include "firmware/himax_arc/tests/bh_test.h"
#include "firmware/himax_arc/tests/tflm_vectors.h"
#include "firmware/inference/testdata/reference_model_output.h"
#include "firmware/model/model_constants.h"
#include "firmware/model/student_final_int8_model_data.h"
#if defined(BIRDHOUSE_ARC_MOCK)
#include "firmware/himax_arc/tests/mock_mli.h"
// The vendor scratch-bank allocator (kernels/scratch_buffers.cc). Declared here
// because its header only compiles for a 32-bit target.
namespace tflite {
namespace ops {
namespace micro {
void init_arc_scratch_buffers(void);
void* get_arc_scratch_buffer(int size);
}  // namespace micro
}  // namespace ops
}  // namespace tflite
#endif

namespace {
std::string g_out;
}

void bh_port_printf(const char* format, ...) {
  char buffer[512];
  va_list args;
  va_start(args, format);
  std::vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  g_out += buffer;
}

namespace {

namespace mi = bh::mi;

#if defined(BIRDHOUSE_ARC_MOCK)
const bool kArc = true;
#else
const bool kArc = false;
#endif

const size_t kArenaBytes = 256 * 1024;
const size_t kGuardBytes = 4096;
const uint8_t kGuardPattern = 0xA5;

struct GuardedArena {
  std::vector<uint8_t> block;
  size_t size;
  explicit GuardedArena(size_t n) : block(n + 2 * kGuardBytes + 16, kGuardPattern), size(n) {}
  uint8_t* arena() {
    uint8_t* p = block.data() + kGuardBytes;
    const size_t mis = reinterpret_cast<uintptr_t>(p) % 16;
    return mis == 0 ? p : p + (16 - mis);
  }
  bool GuardsIntact() {
    const uint8_t* lo = block.data();
    const uint8_t* a = arena();
    for (const uint8_t* p = lo; p < a; ++p) if (*p != kGuardPattern) return false;
    for (const uint8_t* p = a + size; p < lo + block.size(); ++p) if (*p != kGuardPattern) return false;
    return true;
  }
  bool Untouched() {
    for (size_t i = 0; i < block.size(); ++i) if (block[i] != kGuardPattern) return false;
    return true;
  }
};

const unsigned char* Model() { return birdhouse::g_student_final_int8_model_data; }
size_t ModelLen() { return birdhouse::g_student_final_int8_model_data_len; }

// What a reboot does to the wrapper, plus the test controls.
void Reboot() {
  bh::ModelDeinit();
  mi::ModelTestClear();
  g_out.clear();
#if defined(BIRDHOUSE_ARC_MOCK)
  mock_mli::ResetCounters();
#endif
}

bool Has(const char* part) { return g_out.find(part) != std::string::npos; }

size_t LongestLine() {
  size_t longest = 0, start = 0;
  for (size_t i = 0; i < g_out.size(); ++i) {
    if (g_out[i] != '\n') continue;
    if (i - start > longest) longest = i - start;
    start = i + 1;
  }
  return longest;
}

bool MliKernelsRan() {
#if defined(BIRDHOUSE_ARC_MOCK)
  const mock_mli::Counters& c = mock_mli::counters();
  return c.conv2d != 0 || c.depthwise != 0 || c.fully_connected != 0;
#else
  return false;
#endif
}

// Builtin operator code of node `index` of the frozen model.
int OpAt(int index) {
  const tflite::Model* model = tflite::GetModel(Model());
  const auto* op = model->subgraphs()->Get(0)->operators()->Get(static_cast<uint32_t>(index));
  return static_cast<int>(tflite::GetBuiltinCode(model->operator_codes()->Get(op->opcode_index())));
}

int FirstNodeOf(int builtin_code) {
  const int nodes = static_cast<int>(tflite::GetModel(Model())->subgraphs()->Get(0)->operators()->size());
  for (int i = 0; i < nodes; ++i) if (OpAt(i) == builtin_code) return i;
  return -1;
}

int CountNodesOf(int builtin_code) {
  const int nodes = static_cast<int>(tflite::GetModel(Model())->subgraphs()->Get(0)->operators()->size());
  int n = 0;
  for (int i = 0; i < nodes; ++i) if (OpAt(i) == builtin_code) ++n;
  return n;
}

// Address of one field of a flatbuffer table inside a writable copy.
uint8_t* FieldOf(const void* table, flatbuffers::voffset_t field) {
  return const_cast<uint8_t*>(
      reinterpret_cast<const flatbuffers::Table*>(table)->GetAddressOf(field));
}

// Operator code table entry used by node `node` in a writable model copy.
const tflite::OperatorCode* CodeOfNode(std::vector<unsigned char>& copy, int node) {
  const tflite::Model* model = tflite::GetModel(copy.data());
  const auto* op = model->subgraphs()->Get(0)->operators()->Get(static_cast<uint32_t>(node));
  return model->operator_codes()->Get(op->opcode_index());
}

void FillStep(int step, int8_t* out) {
  const int zp = birdhouse::kModelInputZeroPoint;
  for (int i = 0; i < birdhouse::kFeatureElements; ++i) {
    const int delta = (static_cast<int>(birdhouse::kReferenceInputInt8[i]) - zp) * step;
    out[i] = static_cast<int8_t>(zp + delta / 8);  // as bh::RuntimeSelfTestModel
  }
}

int AbsDiff(int a, int b) { return a > b ? a - b : b - a; }

// --- child process probes -----------------------------------------------------
enum Probe {
  kProbeReady = 60,
  kProbeCleanFailure = 61,   // failed, locked, diagnostics consistent
  kProbeNotReached = 62,     // refusal probe: fewer requests than `nth`
  kProbeViolation = 63,      // success although a request was refused, or bad diagnostics
  // The SDK faulted or aborted: it uses some allocation results unchecked.
  kProbeFaultStart = 64,     // before the first kernel Init
  kProbeFaultInit = 65,      // during the kernel Init calls
  kProbeFaultPrepare = 66,   // during the kernel Prepare calls
  kProbeFaultPlan = 67,      // after the last Prepare
  kProbeAbnormal = 68,       // any other ending
};
const int kFaultKinds = 5;

struct Tally {
  unsigned ready, clean, violations, faults[kFaultKinds];
  Tally() : ready(0), clean(0), violations(0), faults() {}
  void Add(Probe r) {
    if (r == kProbeReady) ++ready;
    else if (r == kProbeCleanFailure) ++clean;
    else if (r >= kProbeFaultStart) ++faults[r - kProbeFaultStart];
    else ++violations;
  }
  unsigned fault_total() const {
    unsigned n = 0;
    for (int i = 0; i < kFaultKinds; ++i) n += faults[i];
    return n;
  }
};

// Child process only: classify a fault by how far bring-up had come.
void OnProbeFault(int) {
  const mi::Diag& d = mi::ModelDiag();
  int code = kProbeFaultPlan;
  if (d.inits == 0) code = kProbeFaultStart;
  else if (d.inits < d.nodes) code = kProbeFaultInit;
  else if (d.prepares < d.nodes) code = kProbeFaultPrepare;
  _exit(code);
}

void CatchFaults() {
  signal(SIGSEGV, OnProbeFault);
  signal(SIGBUS, OnProbeFault);
  signal(SIGABRT, OnProbeFault);
  signal(SIGFPE, OnProbeFault);
  signal(SIGILL, OnProbeFault);
}

Probe Wait(pid_t pid) {
  int status = 0;
  if (pid < 0 || waitpid(pid, &status, 0) != pid) return kProbeAbnormal;
  if (!WIFEXITED(status)) return kProbeAbnormal;
  const int code = WEXITSTATUS(status);
  return code >= kProbeReady && code <= kProbeFaultPlan ? static_cast<Probe>(code) : kProbeAbnormal;
}

// Child process only: what a probe that broke a rule looked like.
void Describe(const char* what, size_t value, bh::ModelStatus s) {
  const mi::Diag& d = mi::ModelDiag();
  std::fprintf(stderr, "  VIOLATION %s=%zu status=%s stage=%s locked=%d ready=%d refused=%s "
               "reset_refused=%u fail_node=%d prepares=%d\n",
               what, value, bh::ModelStatusName(s), mi::StageName(d.stage), d.locked ? 1 : 0,
               bh::ModelReady() ? 1 : 0, mi::RequestName(d.refused), d.reset_refused, d.fail_node,
               d.prepares);
}

Probe ProbeArena(size_t arena_bytes) {
  std::fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    Reboot();
    GuardedArena probe(kArenaBytes);
    CatchFaults();
    const bh::ModelStatus s = bh::ModelInit(Model(), ModelLen(), probe.arena(), arena_bytes);
    const mi::Diag& d = mi::ModelDiag();
    if (s == bh::kModelOk) {
      const bool sound = bh::ModelReady() && !d.locked && d.refused == mi::kRequestNone &&
                         d.reset_refused == 0 && probe.GuardsIntact();
      if (!sound) Describe("arena size", arena_bytes, s);
      _exit(sound ? kProbeReady : kProbeViolation);
    }
    // Each failure names its cause: the guard's minimum, a refused request, or
    // the SDK planner finding the remaining arena too small for its plan.
    const bool cause = d.stage == mi::kStageArena || d.stage == mi::kStagePlan ||
                       d.refused != mi::kRequestNone;
    const bool consistent = d.locked && !bh::ModelReady() && d.stage != mi::kStageReady &&
                            d.stage != mi::kStageNotRun && cause && probe.GuardsIntact();
    if (!consistent) Describe("arena size", arena_bytes, s);
    _exit(consistent ? kProbeCleanFailure : kProbeViolation);
  }
  return Wait(pid);
}

Probe ProbeRefusal(mi::Request request, unsigned nth) {
  std::fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    Reboot();
    GuardedArena probe(kArenaBytes);
    mi::ModelTestRefuse(request, nth);
    CatchFaults();
    const bh::ModelStatus s = bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size);
    const mi::Diag& d = mi::ModelDiag();
    if (mi::ModelTestRefusePending()) _exit(s == bh::kModelOk ? kProbeNotReached : kProbeViolation);
    const bool consistent = s != bh::kModelOk && d.locked && !bh::ModelReady() &&
                            d.stage != mi::kStageReady && d.refused == request &&
                            bh::ModelInput() == nullptr &&
                            bh::ModelInvoke() == bh::kModelNotReady && probe.GuardsIntact();
    if (!consistent) Describe("refused request", nth, s);
    _exit(consistent ? kProbeCleanFailure : kProbeViolation);
  }
  return Wait(pid);
}

// Outcome of one bring-up (and optionally one Invoke) with the SDK's own
// kernels under the guard, measured in a child process.
struct VendorRun {
  int status;        // bh::ModelStatus of bring-up
  int stage;         // mi::Stage
  int fail_node;
  int fail_op;
  int fail_status;
  unsigned temp_open;
  unsigned released_nodes;
  unsigned released_buffers;
  int invoke_status;  // bh::ModelStatus of the Invoke, -1 when not run
  int output_q;
  unsigned mli_conv2d, mli_depthwise, mli_fully_connected;
  unsigned bank_overruns, overrun_request, overrun_room, overrun_conv2d, overrun_depthwise;
};

bool VendorKernelsInChild(bool release, bool invoke, VendorRun* out) {
  std::memset(out, 0, sizeof(*out));
  std::fflush(stdout);
  int fd[2];
  if (pipe(fd) != 0) return false;
  const pid_t pid = fork();
  if (pid == 0) {
    close(fd[0]);
    Reboot();
    static int8_t in[birdhouse::kFeatureElements];
    GuardedArena probe(kArenaBytes);
    VendorRun v;
    std::memset(&v, 0, sizeof(v));
    v.invoke_status = -1;
#if defined(BIRDHOUSE_ARC_MOCK)
    // The two 32 KiB banks the vendor kernels copy slices into.
    tflite::ops::micro::init_arc_scratch_buffers();
    const void* bank_a = tflite::ops::micro::get_arc_scratch_buffer(32768);
    const void* bank_b = tflite::ops::micro::get_arc_scratch_buffer(32768);
    tflite::ops::micro::init_arc_scratch_buffers();
    if (bank_a == nullptr || bank_b == nullptr || bank_a == bank_b) _exit(3);
    mock_mli::SetScratchBanks(bank_a, 32768, bank_b, 32768);
#endif
    mi::ModelTestUseVendorKernels(true, release);
    v.status = bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size);
    const mi::Diag& d = mi::ModelDiag();
    v.stage = d.stage;
    v.fail_node = d.fail_node;
    v.fail_op = d.fail_op;
    v.fail_status = d.fail_status;
    v.temp_open = d.temp_open;
    mi::ModelTestReleased(&v.released_nodes, &v.released_buffers);
    if (invoke && v.status == bh::kModelOk) {
      FillStep(4, in);
      std::memcpy(bh::ModelInput(), in, sizeof(in));
      v.invoke_status = bh::ModelInvoke();
      v.output_q = bh::ModelOutputQ();
    }
#if defined(BIRDHOUSE_ARC_MOCK)
    const mock_mli::Counters& c = mock_mli::counters();
    v.mli_conv2d = c.conv2d;
    v.mli_depthwise = c.depthwise;
    v.mli_fully_connected = c.fully_connected;
    v.bank_overruns = c.bank_overruns;
    v.overrun_request = c.first_overrun_request;
    v.overrun_room = c.first_overrun_room;
    v.overrun_conv2d = c.first_overrun_conv2d;
    v.overrun_depthwise = c.first_overrun_depthwise;
#endif
    const bool intact = probe.GuardsIntact();
    const ssize_t n = write(fd[1], &v, sizeof(v));
    _exit(n == static_cast<ssize_t>(sizeof(v)) && intact ? 0 : 2);
  }
  close(fd[1]);
  const ssize_t n = pid < 0 ? -1 : read(fd[0], out, sizeof(*out));
  close(fd[0]);
  int status = 0;
  if (pid < 0 || waitpid(pid, &status, 0) != pid) return false;
  return n == static_cast<ssize_t>(sizeof(*out)) && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Type field of the tensor at position `input` of node `node`, in a model copy.
uint8_t* TypeOfOperand(std::vector<unsigned char>& copy, int node, int input) {
  const tflite::Model* model = tflite::GetModel(copy.data());
  const auto* subgraph = model->subgraphs()->Get(0);
  const int tensor = subgraph->operators()->Get(static_cast<uint32_t>(node))->inputs()->Get(
      static_cast<uint32_t>(input));
  return FieldOf(subgraph->tensors()->Get(static_cast<uint32_t>(tensor)), tflite::Tensor::VT_TYPE);
}

}  // namespace

int main() {
  static int8_t input[birdhouse::kFeatureElements];
  unsigned arena_faults = 0;
  const int conv = static_cast<int>(tflite::BuiltinOperator_CONV_2D);
  const int depthwise = static_cast<int>(tflite::BuiltinOperator_DEPTHWISE_CONV_2D);
  const int mean = static_cast<int>(tflite::BuiltinOperator_MEAN);
  const int first_depthwise = FirstNodeOf(depthwise);
  const int depthwise_nodes = CountNodesOf(depthwise);
  const int fully_connected = static_cast<int>(tflite::BuiltinOperator_FULLY_CONNECTED);
  std::printf("build=%s first_depthwise_node=%d depthwise_nodes=%d\n",
              kArc ? "board kernel selection (ARC MLI variants + mock_mli)" : "host kernel selection",
              first_depthwise, depthwise_nodes);

  BH_CASE("frozen graph: 15 nodes, CONV_2D first, five DEPTHWISE_CONV_2D");
  BH_CHECK(OpAt(0) == conv && first_depthwise == 1 && depthwise_nodes == 5);
  BH_CHECK(CountNodesOf(conv) + depthwise_nodes + CountNodesOf(mean) +
               CountNodesOf(tflite::BuiltinOperator_FULLY_CONNECTED) +
               CountNodesOf(tflite::BuiltinOperator_LOGISTIC) == 15);

  BH_CASE("before bring-up: nothing is ready, nothing is locked");
  Reboot();
  BH_CHECK(!bh::ModelReady() && bh::ModelInput() == nullptr);
  BH_CHECK(bh::ModelInvoke() == bh::kModelNotReady);
  BH_CHECK(!mi::ModelLocked() && !mi::ModelDiag().attempted);
  BH_CHECK(mi::ModelDiag().stage == mi::kStageNotRun);

  BH_CASE("arguments: stage ARGUMENTS, locked, one attempt per boot, arena untouched");
  {
    Reboot();
    GuardedArena arena(kArenaBytes);
    BH_CHECK(bh::ModelInit(nullptr, ModelLen(), arena.arena(), arena.size) == bh::kModelBadArgument);
    BH_CHECK(mi::ModelDiag().stage == mi::kStageArguments && mi::ModelLocked());
    BH_CHECK(mi::ModelDiag().nodes == mi::kUnknown && mi::ModelDiag().fail_node == mi::kUnknown);
    BH_CHECK(Has("BIRDHOUSE MODELDIAG stage=ARGUMENTS status=BAD_ARGUMENT locked=1 nodes=-1"));
    BH_CHECK(Has("kernels=none"));
    // A correct call later in the same boot does not run.
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), arena.arena(), arena.size) == bh::kModelBadArgument);
    BH_CHECK(!bh::ModelReady() && mi::ModelDiag().stage == mi::kStageArguments);
    BH_CHECK(arena.Untouched());
    Reboot();
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), nullptr, arena.size) == bh::kModelBadArgument);
    Reboot();
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), arena.arena(), 0) == bh::kModelBadArgument);
    BH_CHECK(arena.Untouched());
  }

  BH_CASE("flatbuffer and schema: stage named, arena untouched");
  {
    GuardedArena arena(kArenaBytes);
    Reboot();
    BH_CHECK(bh::ModelInit(Model(), 8, arena.arena(), arena.size) == bh::kModelBadFlatbuffer);
    BH_CHECK(mi::ModelDiag().stage == mi::kStageFlatbuffer && mi::ModelLocked());
    Reboot();
    std::vector<unsigned char> bad(Model(), Model() + ModelLen());
    bad[5] ^= 0xFF;  // corrupt the "TFL3" identifier
    BH_CHECK(bh::ModelInit(bad.data(), bad.size(), arena.arena(), arena.size) == bh::kModelBadFlatbuffer);
    BH_CHECK(Has("stage=FLATBUFFER status=BAD_FLATBUFFER locked=1"));

    Reboot();
    std::vector<unsigned char> schema(Model(), Model() + ModelLen());
    uint8_t* version = FieldOf(tflite::GetModel(schema.data()), tflite::Model::VT_VERSION);
    BH_CHECK(version != nullptr);
    if (version != nullptr) version[0] = static_cast<uint8_t>(version[0] + 1);
    BH_CHECK(bh::ModelInit(schema.data(), schema.size(), arena.arena(), arena.size) ==
             bh::kModelSchemaVersion);
    BH_CHECK(mi::ModelDiag().stage == mi::kStageSchema && mi::ModelLocked());
    BH_CHECK(arena.Untouched());
  }

  BH_CASE("operator contract: a changed operator version or operator is refused with its node");
  {
    GuardedArena arena(kArenaBytes);
    Reboot();
    std::vector<unsigned char> copy(Model(), Model() + ModelLen());
    uint8_t* version = FieldOf(CodeOfNode(copy, 0), tflite::OperatorCode::VT_VERSION);
    BH_CHECK(version != nullptr && version[0] == 3);
    if (version != nullptr) version[0] = 5;
    BH_CHECK(bh::ModelInit(copy.data(), copy.size(), arena.arena(), arena.size) ==
             bh::kModelAllocateTensors);
    const mi::Diag& d = mi::ModelDiag();
    BH_CHECK(d.stage == mi::kStageOperators && d.locked && d.fail_node == 0 && d.fail_op == conv &&
             d.fail_op_version == 5 && d.nodes == 15 && d.inits == 0);
    BH_CHECK(Has("stage=OPERATORS status=ALLOCATE_TENSORS locked=1 nodes=15 inits=0 prepares=0 "
                 "fail_node=0 fail_op=CONV_2D fail_opver=5 fail_status=-1"));
    BH_CHECK(arena.Untouched());

    Reboot();
    std::vector<unsigned char> other(Model(), Model() + ModelLen());
    const int mean_node = FirstNodeOf(mean);
    const tflite::OperatorCode* code = CodeOfNode(other, mean_node);
    uint8_t* builtin = FieldOf(code, tflite::OperatorCode::VT_BUILTIN_CODE);
    uint8_t* deprecated = FieldOf(code, tflite::OperatorCode::VT_DEPRECATED_BUILTIN_CODE);
    BH_CHECK(builtin != nullptr && deprecated != nullptr);
    const uint8_t tanh_code = static_cast<uint8_t>(tflite::BuiltinOperator_TANH);
    if (builtin != nullptr) builtin[0] = tanh_code;  // little-endian int32, upper bytes are zero
    if (deprecated != nullptr) deprecated[0] = tanh_code;
    BH_CHECK(bh::ModelInit(other.data(), other.size(), arena.arena(), arena.size) ==
             bh::kModelAllocateTensors);
    BH_CHECK(d.stage == mi::kStageOperators && d.fail_node == mean_node &&
             d.fail_op == static_cast<int>(tflite::BuiltinOperator_TANH));
    BH_CHECK(Has("fail_op=UNKNOWN fail_opver=2"));
    BH_CHECK(!bh::ModelReady() && arena.Untouched());
  }

  BH_CASE("arena below the guard's minimum: stage ARENA, the SDK is not started");
  {
    const size_t sizes[] = {16, 2048, 16 * 1024 - 16};
    for (int i = 0; i < 3; ++i) {
      Reboot();
      GuardedArena arena(kArenaBytes);
      BH_CHECK(bh::ModelInit(Model(), ModelLen(), arena.arena(), sizes[i]) ==
               bh::kModelAllocateTensors);
      const mi::Diag& d = mi::ModelDiag();
      BH_CHECK(d.stage == mi::kStageArena && d.locked && d.refused == mi::kRequestNone &&
               d.arena_size == sizes[i] && d.inits == 0 && d.head_used == 0 && d.tail_used == 0 &&
               d.free_bytes == sizes[i]);
      BH_CHECK(Has("BIRDHOUSE MODELDIAG stage=ARENA status=ALLOCATE_TENSORS locked=1 nodes=15 inits=0"));
      BH_CHECK(arena.GuardsIntact());
    }
  }

  BH_CASE("bring-up: every node initialised and prepared, diagnostics consistent");
  Reboot();
  GuardedArena arena(kArenaBytes);
  const bh::ModelStatus init = bh::ModelInit(Model(), ModelLen(), arena.arena(), arena.size);
  std::printf("  ModelInit -> %s\n%s", bh::ModelStatusName(init), g_out.c_str());
  if (!BH_CHECK(init == bh::kModelOk)) return bh_test::Finish("model_guard");
  const mi::Diag ready = mi::ModelDiag();
  const bh::ModelInfo info = bh::ModelGetInfo();
  BH_CHECK(bh::ModelReady() && !mi::ModelLocked() && ready.attempted);
  BH_CHECK(ready.stage == mi::kStageReady && ready.status == bh::kModelOk);
  BH_CHECK(ready.nodes == 15 && ready.inits == 15 && ready.prepares == 15);
  BH_CHECK(ready.fail_node == mi::kUnknown && ready.fail_op == mi::kUnknown &&
           ready.fail_status == mi::kUnknown && ready.invoke_fail_node == mi::kUnknown);
  BH_CHECK(ready.refused == mi::kRequestNone && ready.refused_bytes == 0);
  BH_CHECK(ready.temp_open == 0 && ready.reset_refused == 0);
  BH_CHECK(ready.arena_size == kArenaBytes);
  BH_CHECK(ready.head_used + ready.tail_used == info.arena_used);
  BH_CHECK(ready.head_used + ready.tail_used + ready.free_bytes == kArenaBytes);
  BH_CHECK(info.arena_used > 0 && info.arena_used < kArenaBytes);
  BH_CHECK(info.input_bytes == static_cast<size_t>(birdhouse::kFeatureElements));
  BH_CHECK(info.input_zero_point == birdhouse::kInputZeroPoint);
  BH_CHECK(info.output_zero_point == birdhouse::kOutputZeroPoint);
  BH_CHECK(bh::ModelBirdThresholdQ() == 45 && bh::ModelInput() != nullptr);
  BH_CHECK(Has("BIRDHOUSE MODELDIAG stage=READY status=OK locked=0 nodes=15 inits=15 prepares=15 "
               "fail_node=-1 fail_op=UNKNOWN fail_opver=-1 fail_status=-1 temp_open=0 "
               "reset_refused=0\n"));
  BH_CHECK(Has("refused=NONE refused_bytes=0 refused_align=0 refused_free=0 kernels=reference "
               "vendor_text=stripped\n"));
  BH_CHECK(LongestLine() <= 300);  // the transport cuts lines at 384 bytes
  std::printf("  arena_used=%zu head=%lu tail=%lu free=%lu\n", info.arena_used, ready.head_used,
              ready.tail_used, ready.free_bytes);

  BH_CASE("a second ModelInit in the same boot returns the result and touches nothing");
  bh::ModelInput()[0] = 77;
  g_out.clear();
  BH_CHECK(bh::ModelInit(Model(), ModelLen(), arena.arena(), arena.size) == bh::kModelOk);
  BH_CHECK(bh::ModelInput()[0] == 77 && mi::ModelDiag().inits == 15 && g_out.empty());

  BH_CASE("reference vectors");
  int8_t first_pass[64] = {0};
  int mismatches = 0, max_abs_diff = 0;
  for (int i = 0; i < bh_test::kReferenceVectorCount; ++i) {
    const bh_test::ReferenceVector& v = bh_test::kReferenceVectors[i];
    bh_test::FillVector(v, input);
    if (!BH_CHECK(bh_test::Fnv1a32(input, sizeof(input)) == v.input_fnv1a32)) continue;
    std::memcpy(bh::ModelInput(), input, sizeof(input));
    if (!BH_CHECK(bh::ModelInvoke() == bh::kModelOk)) continue;
    const int q = bh::ModelOutputQ();
    first_pass[i] = static_cast<int8_t>(q);
    const int diff = AbsDiff(q, v.expected_q);
    if (diff != 0) ++mismatches;
    if (diff > max_abs_diff) max_abs_diff = diff;
    std::printf("  %-24s q=%4d expected=%4d %s%s\n", v.name, q, v.expected_q,
                bh::ModelIsBird() ? "BIRD" : "NON-BIRD", diff == 0 ? "" : "  <-- differs");
    BH_CHECK(q == v.expected_q);
    BH_CHECK(bh::ModelIsBird() == v.expected_is_bird);
  }
  std::printf("  vectors=%d differing=%d max_abs_diff=%d\n", bh_test::kReferenceVectorCount,
              mismatches, max_abs_diff);
  BH_CHECK(mismatches == 0 && max_abs_diff == 0);
  BH_CHECK(mi::ModelDiag().invokes_ok == static_cast<unsigned long>(bh_test::kReferenceVectorCount));

  BH_CASE("tracked reference output (firmware/inference/testdata)");
  bh_test::FillVector(bh_test::kReferenceVectors[0], input);
  std::memcpy(bh::ModelInput(), input, sizeof(input));
  BH_CHECK(bh::ModelInvoke() == bh::kModelOk);
  BH_CHECK(bh::ModelOutputQ() == birdhouse::kReferenceModelOutputInt8);
  BH_CHECK(bh::ModelIsBird() == birdhouse::kReferenceModelOutputIsBird);

  BH_CASE("self-test inputs of the firmware, steps 1..8");
  int selftest_max = 0;
  for (int step = 1; step <= bh::kSelfTestSteps; ++step) {
    FillStep(step, input);
    std::memcpy(bh::ModelInput(), input, sizeof(input));
    if (!BH_CHECK(bh::ModelInvoke() == bh::kModelOk)) continue;
    const int q = bh::ModelOutputQ();
    const int diff = AbsDiff(q, bh::kSelfTestExpectedQ[step]);
    if (diff > selftest_max) selftest_max = diff;
    std::printf("  step=%d out_q=%d expected_q=%d abs_diff=%d\n", step, q,
                bh::kSelfTestExpectedQ[step], diff);
    BH_CHECK(diff == 0);
  }

  BH_CASE("repeated inference is deterministic");
  for (int i = bh_test::kReferenceVectorCount - 1; i >= 0; --i) {
    bh_test::FillVector(bh_test::kReferenceVectors[i], input);
    std::memcpy(bh::ModelInput(), input, sizeof(input));
    BH_CHECK(bh::ModelInvoke() == bh::kModelOk);
    BH_CHECK(bh::ModelOutputQ() == first_pass[i]);
  }
  BH_CHECK(arena.GuardsIntact());
  BH_CHECK(mi::ModelDiag().stage == mi::kStageReady && !mi::ModelLocked());
  // Not one MLI entry point was called, also with the board's kernel selection.
  BH_CHECK(!MliKernelsRan());
#if defined(BIRDHOUSE_ARC_MOCK)
  BH_CHECK(mock_mli::counters().moves == 0 && mock_mli::counters().subtensors == 0);
#endif
  const unsigned long invokes_total = mi::ModelDiag().invokes_ok;

  BH_CASE("vendor kernels under the guard: the defect behind the board failure is named");
  {
    VendorRun v;
    BH_CHECK(VendorKernelsInChild(false, true, &v));
    std::printf("  status=%s stage=%s fail_node=%d fail_op=%s fail_status=%d temp_open=%u\n",
                bh::ModelStatusName(static_cast<bh::ModelStatus>(v.status)),
                mi::StageName(static_cast<mi::Stage>(v.stage)), v.fail_node,
                mi::OperatorName(v.fail_op), v.fail_status, v.temp_open);
    if (kArc) {
      // The vendor ARC DEPTHWISE_CONV_2D Prepare returns success and keeps its
      // temporary tensors: caught at the first depthwise node, nothing runs.
      BH_CHECK(v.status == bh::kModelAllocateTensors && v.stage == mi::kStageTempLeak);
      BH_CHECK(v.fail_node == first_depthwise && v.fail_op == depthwise && v.fail_status == 0);
      BH_CHECK(v.temp_open != 0 && v.invoke_status == -1);
      BH_CHECK(v.mli_conv2d == 0 && v.mli_depthwise == 0 && v.mli_fully_connected == 0);
    } else {
      // The SDK's portable kernels are clean, and they compute what the
      // first-party registrations compute (same value for the same input).
      BH_CHECK(v.status == bh::kModelOk && v.stage == mi::kStageReady && v.temp_open == 0);
      BH_CHECK(v.invoke_status == bh::kModelOk && v.output_q == bh::kSelfTestExpectedQ[4]);
    }
  }

  BH_CASE("vendor kernels, what-if with the leak handed back: the slicing overruns a scratch bank");
  {
    VendorRun v;
    BH_CHECK(VendorKernelsInChild(true, true, &v));
    std::printf("  status=%s released_nodes=%u released_buffers=%u invoke=%d mli_calls=%u/%u/%u "
                "bank_overruns=%u first: request=%u room=%u after conv2d=%u depthwise=%u\n",
                bh::ModelStatusName(static_cast<bh::ModelStatus>(v.status)), v.released_nodes,
                v.released_buffers, v.invoke_status, v.mli_conv2d, v.mli_depthwise,
                v.mli_fully_connected, v.bank_overruns, v.overrun_request, v.overrun_room,
                v.overrun_conv2d, v.overrun_depthwise);
    BH_CHECK(v.status == bh::kModelOk);
    if (kArc) {
      BH_CHECK(v.released_nodes == 5 && v.released_buffers == 60);  // 4 tensors x 3 buffers each
      // First depthwise node (20x125x24, 3x3, stride 1): the second of three
      // slices needs 11 input rows = 33000 bytes; 32456 are left in the bank.
      BH_CHECK(v.bank_overruns != 0);
      BH_CHECK(v.overrun_request == 33000 && v.overrun_room == 32456);
      BH_CHECK(v.overrun_conv2d == 2 && v.overrun_depthwise == 1);
    } else {
      BH_CHECK(v.released_nodes == 0 && v.bank_overruns == 0);
      BH_CHECK(v.invoke_status == bh::kModelOk && v.output_q == bh::kSelfTestExpectedQ[4]);
    }
  }

  BH_CASE("host kernel selection: SDK portable kernels and first-party kernels agree on every vector");
  if (!kArc) {
    Reboot();
    GuardedArena probe(kArenaBytes);
    mi::ModelTestUseVendorKernels(true, false);
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size) == bh::kModelOk);
    BH_CHECK(Has("kernels=vendor"));
    BH_CHECK(bh::ModelGetInfo().arena_used == info.arena_used);
    int differing = 0;
    for (int i = 0; i < bh_test::kReferenceVectorCount; ++i) {
      bh_test::FillVector(bh_test::kReferenceVectors[i], input);
      std::memcpy(bh::ModelInput(), input, sizeof(input));
      BH_CHECK(bh::ModelInvoke() == bh::kModelOk);
      if (bh::ModelOutputQ() != first_pass[i]) ++differing;
    }
    BH_CHECK(differing == 0);
    BH_CHECK(probe.GuardsIntact());
    Reboot();  // the interpreter lives in `probe`
  } else {
    std::printf("  not applicable: this build selects the ARC MLI variants as the SDK kernels\n");
  }

  BH_CASE("a kernel that keeps a temporary buffer after Prepare stops bring-up, whatever the operator");
  {
    GuardedArena probe(kArenaBytes);
    const int leak_nodes[] = {0, first_depthwise, FirstNodeOf(mean), FirstNodeOf(fully_connected), 14};
    for (int i = 0; i < 5; ++i) {
      Reboot();
      mi::ModelTestFailNode(3, leak_nodes[i]);
      BH_CHECK(bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size) ==
               bh::kModelAllocateTensors);
      const mi::Diag& d = mi::ModelDiag();
      BH_CHECK(d.stage == mi::kStageTempLeak && d.fail_node == leak_nodes[i] &&
               d.fail_op == OpAt(leak_nodes[i]) && d.fail_status == 0 && d.locked &&
               d.temp_open == 1 && d.prepares == leak_nodes[i] && !bh::ModelReady());
      BH_CHECK(d.reset_refused == 0 && bh::ModelGetInfo().arena_used == 0);
    }
    BH_CHECK(Has("stage=TEMP_LEAK status=ALLOCATE_TENSORS locked=1 nodes=15 inits=15 prepares=14 "
                 "fail_node=14 fail_op=LOGISTIC fail_opver=2 fail_status=0 temp_open=1 "
                 "reset_refused=0"));
    BH_CHECK(probe.GuardsIntact());
  }

  BH_CASE("first-party kernels refuse operands outside the frozen contract");
  {
    GuardedArena probe(kArenaBytes);
    // {node, input position, new tensor type}
    const int cases[][3] = {
        {0, 1, tflite::TensorType_UINT8},                  // CONV_2D weights
        {0, 2, tflite::TensorType_INT64},                  // CONV_2D bias
        {first_depthwise, 1, tflite::TensorType_INT16},    // DEPTHWISE_CONV_2D weights
        {FirstNodeOf(fully_connected), 2, tflite::TensorType_INT16},  // FULLY_CONNECTED bias
    };
    for (int i = 0; i < 4; ++i) {
      Reboot();
      std::vector<unsigned char> copy(Model(), Model() + ModelLen());
      uint8_t* type = TypeOfOperand(copy, cases[i][0], cases[i][1]);
      BH_CHECK(type != nullptr);
      if (type == nullptr) continue;
      type[0] = static_cast<uint8_t>(cases[i][2]);
      const bh::ModelStatus s = bh::ModelInit(copy.data(), copy.size(), probe.arena(), probe.size);
      const mi::Diag& d = mi::ModelDiag();
      BH_CHECK(s != bh::kModelOk && !bh::ModelReady() && d.locked);
      // Refused by the kernel's Prepare, or earlier by the interpreter itself.
      BH_CHECK(d.stage == mi::kStageStart ||
               (d.stage == mi::kStagePrepare && d.fail_node == cases[i][0] && d.fail_status == 1));
      std::printf("  node=%d input=%d type=%d -> stage=%s fail_node=%d\n", cases[i][0], cases[i][1],
                  cases[i][2], mi::StageName(d.stage), d.fail_node);
    }
    // A rank the frozen graph does not have: the length of a shape vector is
    // raised to five or cut to one.
    const int ranks[][3] = {{0, 1, 5}, {0, 0, 5}, {first_depthwise, 1, 5}, {first_depthwise, 1, 1},
                            {FirstNodeOf(fully_connected), 1, 5}, {FirstNodeOf(fully_connected), 1, 1}};
    for (size_t i = 0; i < sizeof(ranks) / sizeof(ranks[0]); ++i) {
      Reboot();
      std::vector<unsigned char> mutated(Model(), Model() + ModelLen());
      const auto* subgraph = tflite::GetModel(mutated.data())->subgraphs()->Get(0);
      const int tensor = subgraph->operators()->Get(static_cast<uint32_t>(ranks[i][0]))->inputs()->Get(
          static_cast<uint32_t>(ranks[i][1]));
      const auto* shape = subgraph->tensors()->Get(static_cast<uint32_t>(tensor))->shape();
      BH_CHECK(shape != nullptr);
      if (shape == nullptr) continue;
      // A flatbuffer vector starts with its 32-bit length.
      const size_t at = static_cast<size_t>(reinterpret_cast<const unsigned char*>(shape) - mutated.data());
      const uint32_t length = static_cast<uint32_t>(ranks[i][2]);
      BH_CHECK(at + sizeof(length) <= mutated.size());
      std::memcpy(mutated.data() + at, &length, sizeof(length));
      const bh::ModelStatus s =
          bh::ModelInit(mutated.data(), mutated.size(), probe.arena(), probe.size);
      const mi::Diag& d = mi::ModelDiag();
      BH_CHECK(s != bh::kModelOk && !bh::ModelReady() && d.locked);
      BH_CHECK(d.stage == mi::kStagePrepare && d.fail_node >= 0 && d.fail_node <= ranks[i][0] &&
               d.fail_status == 1);
      BH_CHECK(probe.GuardsIntact());
      std::printf("  node=%d input=%d rank=%d -> stage=%s fail_node=%d\n", ranks[i][0], ranks[i][1],
                  ranks[i][2], mi::StageName(d.stage), d.fail_node);
    }
    // A convolution without its bias tensor.
    Reboot();
    std::vector<unsigned char> copy(Model(), Model() + ModelLen());
    const auto* op = tflite::GetModel(copy.data())->subgraphs()->Get(0)->operators()->Get(0);
    int32_t minus_one = -1;
    std::memcpy(const_cast<uint8_t*>(op->inputs()->Data()) + 2 * sizeof(int32_t), &minus_one,
                sizeof(minus_one));
    BH_CHECK(bh::ModelInit(copy.data(), copy.size(), probe.arena(), probe.size) != bh::kModelOk);
    BH_CHECK(mi::ModelDiag().stage == mi::kStagePrepare && mi::ModelDiag().fail_node == 0 &&
             mi::ModelLocked() && !bh::ModelReady());
    BH_CHECK(probe.GuardsIntact());
  }

  BH_CASE("kernel Prepare error: stage PREPARE with node, operator and status; nothing after it");
  {
    GuardedArena probe(kArenaBytes);
    for (int node = 0; node < 15; ++node) {
      Reboot();
      mi::ModelTestFailNode(0, node);
      const bh::ModelStatus s = bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size);
      const mi::Diag& d = mi::ModelDiag();
      BH_CHECK(s == bh::kModelAllocateTensors && !bh::ModelReady() && d.locked);
      BH_CHECK(d.stage == mi::kStagePrepare && d.fail_node == node && d.fail_op == OpAt(node) &&
               d.fail_status == 1 && d.prepares == node && d.inits == 15);
      BH_CHECK(bh::ModelGetInfo().arena_used == 0 && bh::ModelInput() == nullptr);
      BH_CHECK(d.reset_refused == 0);  // stopped before the plan, not after a refused reset
    }
    BH_CHECK(Has("stage=PREPARE status=ALLOCATE_TENSORS locked=1 nodes=15 inits=15 prepares=14 "
                 "fail_node=14 fail_op=LOGISTIC fail_opver=2 fail_status=1"));
    BH_CHECK(probe.GuardsIntact() && !MliKernelsRan());
  }

  BH_CASE("kernel Init without operator data: stage NODE_INIT, the kernel's Prepare is not entered");
  {
    Reboot();
    GuardedArena probe(kArenaBytes);
    mi::ModelTestFailNode(1, 2);
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size) == bh::kModelAllocateTensors);
    const mi::Diag& d = mi::ModelDiag();
    BH_CHECK(d.stage == mi::kStageNodeInit && d.fail_node == 2 && d.fail_op == OpAt(2) &&
             d.prepares == 2 && d.locked && !bh::ModelReady());
    BH_CHECK(Has("stage=NODE_INIT") && probe.GuardsIntact());
  }

  BH_CASE("kernel error during Invoke: stage INVOKE, locked, no output, no second bring-up");
  {
    Reboot();
    GuardedArena probe(kArenaBytes);
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size) == bh::kModelOk);
    FillStep(4, input);
    std::memcpy(bh::ModelInput(), input, sizeof(input));
    BH_CHECK(bh::ModelInvoke() == bh::kModelOk);
    const int8_t good = bh::ModelOutputQ();
    mi::ModelTestFailNode(2, 6);
    g_out.clear();
    std::memcpy(bh::ModelInput(), input, sizeof(input));
    BH_CHECK(bh::ModelInvoke() == bh::kModelInvokeFailed);
    const mi::Diag& d = mi::ModelDiag();
    BH_CHECK(d.stage == mi::kStageInvoke && d.locked && !bh::ModelReady());
    BH_CHECK(d.invoke_fail_node == 6 && d.invoke_fail_op == OpAt(6) && d.invoke_fail_status == 1 &&
             d.invokes_ok == 1);
    BH_CHECK(Has("BIRDHOUSE MODELDIAG stage=INVOKE status=OK locked=1"));
    BH_CHECK(Has("BIRDHOUSE MODELDIAG invoke fail_node=6 fail_op=") && Has("invokes_ok=1\n"));
    BH_CHECK(bh::ModelOutputQ() == good);  // the last good value is kept, not a new one
    BH_CHECK(bh::ModelInput() == nullptr && bh::ModelInvoke() == bh::kModelNotReady);
    mi::ModelTestClear();
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size) == bh::kModelInvokeFailed);
    BH_CHECK(!bh::ModelReady() && d.inits == 15 && d.stage == mi::kStageInvoke);
    BH_CHECK(probe.GuardsIntact());
  }

  BH_CASE("self-test verdict lock: stage SELFTEST, first cause kept");
  {
    Reboot();
    GuardedArena probe(kArenaBytes);
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size) == bh::kModelOk);
    g_out.clear();
    mi::ModelLockSelfTest(4, 9);
    const mi::Diag& d = mi::ModelDiag();
    BH_CHECK(d.stage == mi::kStageSelfTest && d.locked && !bh::ModelReady() &&
             d.selftest_step == 4 && d.selftest_abs_diff == 9);
    BH_CHECK(Has("BIRDHOUSE MODELDIAG selftest step=4 abs_diff=9 invokes_ok=0"));
    mi::ModelLockSelfTest(5, 1);
    BH_CHECK(d.selftest_step == 4 && d.selftest_abs_diff == 9);
    BH_CHECK(bh::ModelInit(Model(), ModelLen(), probe.arena(), probe.size) == bh::kModelNotReady);
    BH_CHECK(bh::ModelInvoke() == bh::kModelNotReady);
  }

  // Fault injection: one arena request of the chosen class is refused although
  // the arena has room. The guard must never report a ready model afterwards.
  // Where the SDK uses the refused result unchecked the child faults; that is
  // counted per phase (start / kernel Init / kernel Prepare / plan / other).
  BH_CASE("injected arena refusals: reported with their class, never a ready model");
  {
    const mi::Request classes[] = {mi::kRequestPersistent, mi::kRequestTemp, mi::kRequestHead};
    for (int c = 0; c < 3; ++c) {
      Tally t;
      unsigned requests = 0;
      for (unsigned nth = 1; nth <= 4000; ++nth) {
        const Probe r = ProbeRefusal(classes[c], nth);
        if (r == kProbeNotReached) break;
        ++requests;
        t.Add(r);
      }
      std::printf("  class=%s requests=%u clean_failure=%u sdk_fault=%u (start=%u init=%u prepare=%u "
                  "plan=%u other=%u) ready=%u violations=%u\n",
                  mi::RequestName(classes[c]), requests, t.clean, t.fault_total(), t.faults[0],
                  t.faults[1], t.faults[2], t.faults[3], t.faults[4], t.ready, t.violations);
      BH_CHECK(requests != 0 && requests < 4000);
      BH_CHECK(t.violations == 0 && t.ready == 0 && t.clean != 0);
    }
  }

  // No injection: the arena is really too small. With the guard's own checks
  // in front of the SDK allocator every size must end in a clean, reported
  // refusal: no fault, no ready model.
  BH_CASE("arena too small: every size below the requirement is refused cleanly");
  size_t min_arena = 0;
  {
    BH_CHECK(ProbeArena(kArenaBytes) == kProbeReady);
    BH_CHECK(ProbeArena(16 * 1024) != kProbeReady);
    size_t lo = 16 * 1024, hi = kArenaBytes;  // lo fails, hi succeeds
    while (hi - lo > 16) {
      const size_t mid = ((lo + hi) / 2) & ~static_cast<size_t>(15);
      if (ProbeArena(mid) == kProbeReady) hi = mid; else lo = mid;
    }
    min_arena = hi;
    Tally t;
    std::vector<size_t> sizes;
    for (size_t size = 16; size < 16 * 1024; size += 16) sizes.push_back(size);
    for (size_t size = 16 * 1024; size < min_arena; size += 1024) sizes.push_back(size);
    for (size_t size = min_arena - 4096; size < min_arena; size += 16) {
      if (size % 1024 != 0) sizes.push_back(size);
    }
    for (size_t i = 0; i < sizes.size(); ++i) {
      const Probe r = ProbeArena(sizes[i]);
      if (r >= kProbeFaultStart) std::printf("  sdk fault: arena size=%zu code=%d\n", sizes[i], r);
      t.Add(r);
    }
    Tally above;
    for (size_t size = min_arena; size <= min_arena + 4096; size += 16) above.Add(ProbeArena(size));
    std::printf("  minimum_arena_bytes=%zu arena_used=%zu below: clean_failure=%u sdk_fault=%u "
                "(start=%u init=%u prepare=%u plan=%u other=%u) ready=%u violations=%u; "
                "at or above: ready=%u other=%u; margin_at_256KiB=%ld\n",
                min_arena, info.arena_used, t.clean, t.fault_total(), t.faults[0], t.faults[1],
                t.faults[2], t.faults[3], t.faults[4], t.ready, t.violations, above.ready,
                above.clean + above.violations + above.fault_total(),
                static_cast<long>(kArenaBytes) - static_cast<long>(min_arena));
    BH_CHECK(t.violations == 0 && t.ready == 0 && t.clean != 0);
    BH_CHECK(t.fault_total() == 0);
    BH_CHECK(above.ready == 257 && above.clean + above.violations + above.fault_total() == 0);
    BH_CHECK(kArenaBytes >= min_arena + 64 * 1024);
    arena_faults = t.fault_total();
  }

  std::printf("RESULT {\"build\":\"%s\",\"kernels\":\"reference\",\"arena_used_bytes\":%zu,"
              "\"minimum_arena_bytes\":%zu,\"head_bytes\":%lu,\"tail_bytes\":%lu,"
              "\"vectors\":%d,\"vectors_differing\":%d,\"vectors_max_abs_diff\":%d,"
              "\"selftest_max_abs_diff\":%d,\"invokes\":%lu,\"small_arena_sdk_faults\":%u,"
              "\"pointer_bits\":%d}\n",
              kArc ? "arcmock" : "host", info.arena_used, min_arena, ready.head_used,
              ready.tail_used, bh_test::kReferenceVectorCount, mismatches, max_abs_diff,
              selftest_max, invokes_total, arena_faults, static_cast<int>(sizeof(void*) * 8));
  Reboot();
  return bh_test::Finish("model_guard");
}
