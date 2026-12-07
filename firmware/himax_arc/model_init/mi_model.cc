// Guarded TFLite Micro wrapper: the model-init recovery profile's implementation
// of birdhouse/bh_model.h (linked instead of birdhouse/bh_model.cc).
//
// Differences from the earlier wrapper, all first-party and all through public
// interfaces of the pinned SDK (nothing in the vendor tree is edited):
//
//   kernels      CONV_2D, DEPTHWISE_CONV_2D and FULLY_CONNECTED run the SDK's
//                reference arithmetic through mi_kernels.cc instead of the
//                vendor ARC MLI variants (mi_kernels.h says why). MEAN and
//                LOGISTIC are the SDK kernels as before.
//   observation  The arena allocator is a first-party subclass that forwards
//                every request unchanged and records what the vendor build
//                cannot report (its error text is compiled out): refused
//                requests with size and alignment, head/tail use, temporary
//                buffers still allocated. Kernel Init/Prepare/Invoke are entered
//                through first-party functions that record the first failing
//                node.
//   fail closed  A kernel that leaves temporary buffers allocated after Prepare
//                stops bring-up at that node. The earlier wrapper kept going,
//                and the interpreter then committed a memory plan built from
//                incomplete bookkeeping. Bring-up stops at the first failure.
//   determinism  The arena is cleared before use.
//   one attempt  Bring-up runs once per boot. A failure, a kernel error during
//                Invoke or a rejected self-test locks the model until reboot.
//
// Model bytes, operators, tensor contract and quantisation are unchanged.
#include "firmware/himax_arc/model_init/mi_model.h"

#include <cmath>
#include <cstring>
#include <new>

#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/model/model_constants.h"

#include "edge-impulse-sdk/tensorflow/lite/c/common.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/memory_helpers.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/memory_planner/greedy_memory_planner.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_allocator.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_arena_constants.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_interpreter.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_log.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/single_arena_buffer_allocator.h"
#include "edge-impulse-sdk/tensorflow/lite/schema/schema_generated.h"
#include "edge-impulse-sdk/tensorflow/lite/schema/schema_utils.h"
#include "firmware/himax_arc/model_init/mi_kernels.h"

namespace bh {
namespace {

using mi::Diag;
using mi::kUnknown;

// ---------------------------------------------------------------------------
// Frozen operator contract. Must match birdhouse/model_manifest.json; checked
// by tools/himax/tests/test_model_init.py.
// ---------------------------------------------------------------------------
enum Kind { kConv = 0, kDepthwise = 1, kMean = 2, kFullyConnected = 3, kLogistic = 4, kKinds = 5 };

struct Contract {
  tflite::BuiltinOperator code;
  int version;
  const char* name;
  tflite::TfLiteBridgeBuiltinParseFunction parser;
};

const Contract kContract[kKinds] = {
    {tflite::BuiltinOperator_CONV_2D, 3, "CONV_2D", tflite::ParseConv2D},
    {tflite::BuiltinOperator_DEPTHWISE_CONV_2D, 3, "DEPTHWISE_CONV_2D", tflite::ParseDepthwiseConv2D},
    {tflite::BuiltinOperator_MEAN, 2, "MEAN", tflite::ParseReducer},
    {tflite::BuiltinOperator_FULLY_CONNECTED, 4, "FULLY_CONNECTED", tflite::ParseFullyConnected},
    {tflite::BuiltinOperator_LOGISTIC, 2, "LOGISTIC", tflite::ParseLogistic},
};

TfLiteRegistration g_kernel[kKinds];   // what runs the operator
TfLiteRegistration g_guarded[kKinds];  // the same, entered through the functions below

// The graph may not be larger than this; the frozen model has 15 nodes.
const int kMaxNodes = 64;
// Bytes the arena must offer before bring-up starts. Between here and the
// memory plan the SDK uses several allocation results unchecked, so the guard
// does not let it start short of memory. Everything the frozen model needs
// besides the planned tensor area (allocator objects, node and tensor tables,
// operator data, temporaries of one Prepare) stays below 11 KiB with 64-bit
// pointers and is smaller on the board; the tensor area itself is requested
// in one checked step. tests/test_model_guard.cc sweeps the arena size.
const size_t kMinArenaBytes = 16 * 1024;
// Bytes that stay free between the head buffer and the persistent tail.
const size_t kHeadReserve = 1024;

Diag g_diag = Diag();
ModelInfo g_info = ModelInfo();
const char* g_kernels = "none";
bool g_ready = false;
int8_t g_last_output = 0;
const tflite::Model* g_model = nullptr;
int g_init_calls = 0;     // ordinal of the next kernel Init == node index
int g_prepare_calls = 0;  // ordinal of the next kernel Prepare == node index
int g_invoke_calls = 0;   // ordinal within one Invoke == node index

#if defined(BIRDHOUSE_HOST_BUILD)
// Host tests only (see mi_model.h). None of this exists in the firmware.
const int kLedger = 48;
bool g_test_vendor_kernels = false;
bool g_test_release = false;
unsigned g_test_released_nodes = 0;
unsigned g_test_released_buffers = 0;
mi::Request g_test_refuse = mi::kRequestNone;
unsigned g_test_refuse_nth = 0;
int g_test_fail_stage = -1;
int g_test_fail_node = -1;
int g_test_skew = 0;
bool TestFails(int stage, int node) { return g_test_fail_stage == stage && g_test_fail_node == node; }
#else
bool TestFails(int, int) { return false; }
#endif

// ---------------------------------------------------------------------------
// Arena: forwards every request to the SDK allocator and keeps notes.
// ---------------------------------------------------------------------------
class GuardArena : public tflite::SingleArenaBufferAllocator {
 public:
  GuardArena(uint8_t* buffer, size_t size)
      : tflite::SingleArenaBufferAllocator(buffer, size), open_(0) {}

  // The SDK allocator has two holes when the arena runs out, both closed here
  // by refusing the request before it is forwarded:
  //   - a persistent request is checked against the head only, so it can be
  //     placed over temporary buffers that are still in use;
  //   - once the temporary area has passed the tail, the room computed for a
  //     temporary request wraps around and the request succeeds.
  uint8_t* AllocatePersistentBuffer(size_t size, size_t alignment) override {
    uint8_t* p = Refused(mi::kRequestPersistent) || !FitsBelowTail(size, alignment)
                     ? nullptr
                     : tflite::SingleArenaBufferAllocator::AllocatePersistentBuffer(size, alignment);
    if (p == nullptr) Note(mi::kRequestPersistent, size, alignment);
    return p;
  }

  uint8_t* AllocateTemp(size_t size, size_t alignment) override {
    uint8_t* p = Refused(mi::kRequestTemp) || !FitsAboveTemp(size, alignment)
                     ? nullptr
                     : tflite::SingleArenaBufferAllocator::AllocateTemp(size, alignment);
    if (p == nullptr) {
      Note(mi::kRequestTemp, size, alignment);
      return nullptr;
    }
    ++open_;
    Remember(p);
    return p;
  }

  void DeallocateTemp(uint8_t* buffer) override {
    tflite::SingleArenaBufferAllocator::DeallocateTemp(buffer);
    if (open_ > 0) --open_;
    Forget(buffer);
  }

  uint8_t* AllocateResizableBuffer(size_t size, size_t alignment) override {
    uint8_t* p = Refused(mi::kRequestHead) || !FitsHead(size, alignment)
                     ? nullptr
                     : tflite::SingleArenaBufferAllocator::AllocateResizableBuffer(size, alignment);
    if (p == nullptr) Note(mi::kRequestHead, size, alignment);
    return p;
  }

  TfLiteStatus ResizeBuffer(uint8_t* buffer, size_t size, size_t alignment) override {
    const TfLiteStatus s =
        Refused(mi::kRequestHead) || !FitsHead(size, alignment)
            ? kTfLiteError
            : tflite::SingleArenaBufferAllocator::ResizeBuffer(buffer, size, alignment);
    if (s != kTfLiteOk) Note(mi::kRequestHead, size, alignment);
    return s;
  }

  TfLiteStatus ReserveNonPersistentOverlayMemory(size_t size, size_t alignment) override {
    const TfLiteStatus s =
        Refused(mi::kRequestHead) || !FitsHead(size, alignment)
            ? kTfLiteError
            : tflite::SingleArenaBufferAllocator::ReserveNonPersistentOverlayMemory(size, alignment);
    if (s != kTfLiteOk) Note(mi::kRequestHead, size, alignment);
    return s;
  }

  TfLiteStatus ResetTempAllocations() override {
    const TfLiteStatus s = tflite::SingleArenaBufferAllocator::ResetTempAllocations();
    if (s != kTfLiteOk) ++g_diag.reset_refused;
    return s;
  }

  // Temporary buffers handed out and not yet returned. The SDK allocator keeps
  // its own count and checksum; both must agree that nothing is outstanding.
  unsigned open() const { return open_; }
  bool Clean() { return open_ == 0 && tflite::SingleArenaBufferAllocator::IsAllTempDeallocated(); }

  // Bytes between the top of the temporary area and the persistent tail. The
  // checks above keep the first at or below the second.
  size_t Room() const { return GetAvailableMemory(1); }

  void Snapshot() const {
    g_diag.head_used = static_cast<unsigned long>(GetNonPersistentUsedBytes());
    g_diag.tail_used = static_cast<unsigned long>(GetPersistentUsedBytes());
    g_diag.free_bytes = static_cast<unsigned long>(Room());
    g_diag.temp_open = open_;
  }

#if defined(BIRDHOUSE_HOST_BUILD)
  // Host what-if only: hands back every temp buffer that is still allocated.
  // Returns the number released, or -1 when the ledger is not exact.
  int ReleaseOpen() {
    if (untracked_ != 0 || tracked_ != static_cast<int>(open_)) return -1;
    const int n = tracked_;
    for (int i = 0; i < n; ++i) tflite::SingleArenaBufferAllocator::DeallocateTemp(ledger_[i]);
    tracked_ = 0;
    open_ = 0;
    return tflite::SingleArenaBufferAllocator::IsAllTempDeallocated() ? n : -1;
  }
#endif

 private:
  static bool PowerOfTwo(size_t alignment) {
    return alignment != 0 && (alignment & (alignment - 1)) == 0;
  }

  bool FitsBelowTail(size_t size, size_t alignment) const {
    const size_t room = Room();
    if (!PowerOfTwo(alignment) || size > room) return false;
    const uint8_t* temp_top = tail() - room;
    return tflite::AlignPointerDown(tail() - size, alignment) >= temp_top;
  }

  bool FitsAboveTemp(size_t size, size_t alignment) const {
    if (!PowerOfTwo(alignment)) return false;
    const uint8_t* aligned = tflite::AlignPointerUp(tail() - Room(), alignment);
    return aligned <= tail() && size <= static_cast<size_t>(tail() - aligned);
  }

  // The head buffer starts at the bottom of the arena and grows towards the
  // tail. It must stop kHeadReserve bytes short of it: after the head has taken
  // its final size the SDK still allocates the input and output tensor
  // descriptors (about 200 bytes) and uses the result unchecked.
  bool FitsHead(size_t size, size_t alignment) const {
    if (!PowerOfTwo(alignment)) return false;
    const uint8_t* aligned = tflite::AlignPointerUp(GetOverlayMemoryAddress(), alignment);
    if (aligned > tail()) return false;
    const size_t room = static_cast<size_t>(tail() - aligned);
    return size <= room && room - size >= kHeadReserve;
  }

  void Note(mi::Request request, size_t size, size_t alignment) {
    if (g_diag.refused != mi::kRequestNone) return;  // keep the first one
    g_diag.refused = request;
    g_diag.refused_bytes = static_cast<unsigned long>(size);
    g_diag.refused_align = static_cast<unsigned long>(alignment);
    g_diag.refused_free = static_cast<unsigned long>(Room());
  }

#if defined(BIRDHOUSE_HOST_BUILD)
  bool Refused(mi::Request request) {
    return g_test_refuse == request && g_test_refuse_nth != 0 && --g_test_refuse_nth == 0;
  }
  void Remember(uint8_t* p) {
    if (tracked_ < kLedger) ledger_[tracked_++] = p; else ++untracked_;
  }
  void Forget(uint8_t* p) {
    for (int i = 0; i < tracked_; ++i) {
      if (ledger_[i] == p) {
        ledger_[i] = ledger_[--tracked_];
        return;
      }
    }
  }
  uint8_t* ledger_[kLedger];
  int tracked_ = 0;
  int untracked_ = 0;
#else
  bool Refused(mi::Request) { return false; }
  void Remember(uint8_t*) {}
  void Forget(uint8_t*) {}
#endif

  unsigned open_;
};

// ---------------------------------------------------------------------------
// Kernel entry points.
// ---------------------------------------------------------------------------
GuardArena* g_guard = nullptr;

// Operator code and version of node `index` in the model; false if there is none.
bool OperatorAt(int index, int* code, int* version) {
  if (g_model == nullptr || index < 0) return false;
  const auto* subgraphs = g_model->subgraphs();
  if (subgraphs == nullptr || subgraphs->size() == 0) return false;
  const auto* operators = subgraphs->Get(0)->operators();
  const auto* codes = g_model->operator_codes();
  if (operators == nullptr || codes == nullptr || index >= static_cast<int>(operators->size())) {
    return false;
  }
  const uint32_t at = operators->Get(static_cast<uint32_t>(index))->opcode_index();
  if (at >= codes->size()) return false;
  *code = static_cast<int>(tflite::GetBuiltinCode(codes->Get(at)));
  *version = codes->Get(at)->version();
  return true;
}

// True once the arena has refused any request during this bring-up. A bring-up
// that ends ready has had none.
bool ArenaRefusedSomething() {
  return g_diag.refused != mi::kRequestNone || g_diag.reset_refused != 0;
}

TfLiteStatus StopAt(mi::Stage stage, int node, int status) {
  if (g_diag.fail_node == kUnknown && g_diag.stage == mi::kStageNotRun) {
    g_diag.stage = stage;
    g_diag.fail_node = node;
    g_diag.fail_status = status;
    int code = kUnknown, version = kUnknown;
    if (OperatorAt(node, &code, &version)) {
      g_diag.fail_op = code;
      g_diag.fail_op_version = version;
    }
  }
  return kTfLiteError;
}

bool NodeIs(int node, int kind) {
  int code = kUnknown, version = kUnknown;
  return OperatorAt(node, &code, &version) && code == static_cast<int>(kContract[kind].code);
}

void* NodeInit(int kind, TfLiteContext* context, const char* buffer, size_t length) {
  const int node = g_init_calls++;
  const TfLiteRegistration& kernel = g_kernel[kind];
  void* data = nullptr;
  if (kernel.init != nullptr && !TestFails(1, node)) data = kernel.init(context, buffer, length);
  ++g_diag.inits;
  return data;
}

TfLiteStatus NodePrepare(int kind, TfLiteContext* context, TfLiteNode* node_data) {
  const int node = g_prepare_calls++;
  const TfLiteRegistration& kernel = g_kernel[kind];
  // The interpreter prepares the nodes in order, one call each. Anything else
  // means the guard's view of the graph is wrong: stop.
  if (!NodeIs(node, kind)) return StopAt(mi::kStagePrepare, node, kUnknown);
  // Every kernel of this model allocates its operator data in Init and uses it
  // in Prepare without a check.
  if (kernel.init != nullptr && node_data->user_data == nullptr) {
    return StopAt(mi::kStageNodeInit, node, kUnknown);
  }
  if (!g_guard->Clean()) return StopAt(mi::kStageTempLeak, node, kUnknown);
  // The SDK does not look at the result of its bookkeeping between two nodes.
  if (ArenaRefusedSomething()) return StopAt(mi::kStageArenaRequest, node, kUnknown);

  TfLiteStatus status = kTfLiteOk;
  if (TestFails(0, node)) {
    status = kTfLiteError;
  } else if (kernel.prepare != nullptr) {
    status = kernel.prepare(context, node_data);
  }
  if (status != kTfLiteOk) {
    g_guard->Snapshot();
    return StopAt(mi::kStagePrepare, node, static_cast<int>(status));
  }
  if (TestFails(3, node)) g_guard->AllocateTemp(16, 4);  // host tests: a leaking kernel

  if (!g_guard->Clean()) {
#if defined(BIRDHOUSE_HOST_BUILD)
    // What-if for the host analysis of the vendor kernels; never in the firmware.
    if (g_test_release && kind == kDepthwise) {
      const int released = g_guard->ReleaseOpen();
      if (released >= 0) {
        ++g_test_released_nodes;
        g_test_released_buffers += static_cast<unsigned>(released);
        ++g_diag.prepares;
        return kTfLiteOk;
      }
    }
#endif
    // The kernel returned success but kept temporary buffers. The interpreter
    // would skip its bookkeeping for this node and fail later without a trace.
    g_guard->Snapshot();
    return StopAt(mi::kStageTempLeak, node, static_cast<int>(status));
  }
  ++g_diag.prepares;
  return kTfLiteOk;
}

TfLiteStatus NodeInvoke(int kind, TfLiteContext* context, TfLiteNode* node_data) {
  const int node = g_invoke_calls++;
  const TfLiteRegistration& kernel = g_kernel[kind];
  TfLiteStatus status = kTfLiteError;
  if (kernel.invoke != nullptr && !TestFails(2, node)) status = kernel.invoke(context, node_data);
  if (status != kTfLiteOk && g_diag.invoke_fail_node == kUnknown) {
    g_diag.invoke_fail_node = node;
    g_diag.invoke_fail_status = static_cast<int>(status);
    int code = kUnknown, version = kUnknown;
    if (OperatorAt(node, &code, &version)) {
      g_diag.invoke_fail_op = code;
      g_diag.invoke_fail_op_version = version;
    }
  }
  return status;
}

// One set of plain functions per operator kind: a registration holds function
// pointers, not objects.
template <int K>
void* InitFor(TfLiteContext* context, const char* buffer, size_t length) {
  return NodeInit(K, context, buffer, length);
}
template <int K>
TfLiteStatus PrepareFor(TfLiteContext* context, TfLiteNode* node) {
  return NodePrepare(K, context, node);
}
template <int K>
TfLiteStatus InvokeFor(TfLiteContext* context, TfLiteNode* node) {
  return NodeInvoke(K, context, node);
}

template <int K>
void Guard(const TfLiteRegistration& kernel) {
  g_kernel[K] = kernel;
  g_guarded[K] = kernel;
  g_guarded[K].builtin_code = kContract[K].code;
  g_guarded[K].init = InitFor<K>;
  g_guarded[K].prepare = PrepareFor<K>;
  g_guarded[K].invoke = InvokeFor<K>;
}

const char* FillKernels() {
  Guard<kMean>(tflite::Register_MEAN());
  Guard<kLogistic>(tflite::Register_LOGISTIC());
#if defined(BIRDHOUSE_HOST_BUILD)
  if (g_test_vendor_kernels) {
    Guard<kConv>(tflite::Register_CONV_2D());
    Guard<kDepthwise>(tflite::Register_DEPTHWISE_CONV_2D());
    Guard<kFullyConnected>(tflite::Register_FULLY_CONNECTED());
    return "vendor";
  }
#endif
  Guard<kConv>(mi::ReferenceConv2D());
  Guard<kDepthwise>(mi::ReferenceDepthwiseConv2D());
  Guard<kFullyConnected>(mi::ReferenceFullyConnected());
  return "reference";
}

int KindOf(int code) {
  for (int k = 0; k < kKinds; ++k) {
    if (static_cast<int>(kContract[k].code) == code) return k;
  }
  return kUnknown;
}

// Exactly the five operators of the model, each with its SDK parser.
class GuardResolver : public tflite::MicroOpResolver {
 public:
  const TfLiteRegistration* FindOp(tflite::BuiltinOperator op) const override {
    const int kind = KindOf(static_cast<int>(op));
    return kind == kUnknown ? nullptr : &g_guarded[kind];
  }
  const TfLiteRegistration* FindOp(const char*) const override { return nullptr; }
  tflite::TfLiteBridgeBuiltinParseFunction GetOpDataParser(
      tflite::BuiltinOperator op) const override {
    const int kind = KindOf(static_cast<int>(op));
    return kind == kUnknown ? nullptr : kContract[kind].parser;
  }
};

// Objects are built in place: no heap, no static constructor or destructor.
alignas(alignof(GuardResolver)) unsigned char g_resolver_storage[sizeof(GuardResolver)];
alignas(alignof(GuardArena)) unsigned char g_guard_storage[sizeof(GuardArena)];
alignas(alignof(tflite::MicroInterpreter))
    unsigned char g_interpreter_storage[sizeof(tflite::MicroInterpreter)];
GuardResolver* g_resolver = nullptr;
tflite::MicroInterpreter* g_interpreter = nullptr;

bool NearlyEqual(float a, float b) {
  const float diff = std::fabs(a - b);
  const float scale = std::fabs(b) > 1e-12f ? std::fabs(b) : 1e-12f;
  return diff <= scale * 1e-5f;
}

void DestroyInterpreter() {
  if (g_interpreter != nullptr) {
    g_interpreter->~MicroInterpreter();
    g_interpreter = nullptr;
  }
  g_ready = false;
}

Diag FreshDiag() {
  Diag d = Diag();
  d.stage = mi::kStageNotRun;
  d.status = kModelNotReady;
  d.nodes = kUnknown;
  d.fail_node = d.fail_op = d.fail_op_version = d.fail_status = kUnknown;
  d.invoke_fail_node = d.invoke_fail_op = d.invoke_fail_op_version = d.invoke_fail_status = kUnknown;
  d.selftest_step = d.selftest_abs_diff = kUnknown;
  d.refused = mi::kRequestNone;
  return d;
}

// The model may only contain the frozen operators at their frozen versions.
bool OperatorsMatch(const tflite::Model* model) {
  const auto* subgraphs = model->subgraphs();
  if (subgraphs == nullptr || subgraphs->size() != 1) return false;
  const auto* operators = subgraphs->Get(0)->operators();
  if (operators == nullptr || operators->size() == 0 ||
      operators->size() > static_cast<uint32_t>(kMaxNodes)) {
    return false;
  }
  g_diag.nodes = static_cast<int>(operators->size());
  for (int node = 0; node < g_diag.nodes; ++node) {
    int code = kUnknown, version = kUnknown;
    const bool found = OperatorAt(node, &code, &version);
    const int kind = found ? KindOf(code) : kUnknown;
    if (kind == kUnknown || kContract[kind].version != version || g_kernel[kind].invoke == nullptr) {
      g_diag.fail_node = node;
      g_diag.fail_op = code;
      g_diag.fail_op_version = version;
      return false;
    }
  }
  return true;
}

ModelStatus Stop(mi::Stage stage, ModelStatus status) {
  if (g_diag.stage == mi::kStageNotRun) g_diag.stage = stage;
  if (g_guard != nullptr) g_guard->Snapshot();
  DestroyInterpreter();
  return status;
}

ModelStatus BringUp(const unsigned char* model_data, size_t model_len, uint8_t* arena,
                    size_t arena_size) {
  if (model_data == nullptr || arena == nullptr || arena_size == 0) {
    return Stop(mi::kStageArguments, kModelBadArgument);
  }
  // A TFLite flatbuffer carries the file identifier "TFL3" at offset 4.
  if (model_len < 16 || std::memcmp(model_data + 4, "TFL3", 4) != 0) {
    return Stop(mi::kStageFlatbuffer, kModelBadFlatbuffer);
  }
  const tflite::Model* model = tflite::GetModel(model_data);
  if (model == nullptr || model->version() != TFLITE_SCHEMA_VERSION) {
    return Stop(mi::kStageSchema, kModelSchemaVersion);
  }
  g_model = model;
  g_kernels = FillKernels();
  if (!OperatorsMatch(model)) return Stop(mi::kStageOperators, kModelAllocateTensors);

  // Same arena layout as MicroAllocator::Create(arena, size) of the SDK, with
  // the buffer allocator replaced by the observing subclass (kept outside the
  // arena) and every byte of the arena defined.
  std::memset(arena, 0, arena_size);
  uint8_t* aligned = tflite::AlignPointerUp(arena, tflite::MicroArenaBufferAlignment());
  if (aligned >= arena + arena_size) return Stop(mi::kStageArena, kModelAllocateTensors);
  const size_t aligned_size = static_cast<size_t>(arena + arena_size - aligned);
  g_guard = new (g_guard_storage) GuardArena(aligned, aligned_size);
  if (g_guard->Room() < kMinArenaBytes) return Stop(mi::kStageArena, kModelAllocateTensors);
  uint8_t* planner_buffer = g_guard->AllocatePersistentBuffer(
      sizeof(tflite::GreedyMemoryPlanner), alignof(tflite::GreedyMemoryPlanner));
  if (planner_buffer == nullptr) return Stop(mi::kStageArena, kModelAllocateTensors);
  tflite::GreedyMemoryPlanner* planner = new (planner_buffer) tflite::GreedyMemoryPlanner();
  tflite::MicroAllocator* allocator = tflite::MicroAllocator::Create(g_guard, planner);
  if (allocator == nullptr) return Stop(mi::kStageArena, kModelAllocateTensors);

  g_resolver = new (g_resolver_storage) GuardResolver();
  g_interpreter = new (g_interpreter_storage) tflite::MicroInterpreter(model, *g_resolver, allocator);

  // "false": stop at the first node that cannot be prepared.
  if (g_interpreter->AllocateTensors(false) != kTfLiteOk) {
    mi::Stage stage = mi::kStagePlan;
    if (g_diag.inits == 0) {
      stage = mi::kStageStart;
    } else if (g_diag.prepares != g_diag.nodes) {
      stage = mi::kStagePrepare;  // normally already recorded with its node
    }
    return Stop(stage, kModelAllocateTensors);
  }
  if (!g_guard->Clean()) return Stop(mi::kStageTempLeak, kModelAllocateTensors);
  if (ArenaRefusedSomething()) return Stop(mi::kStageArenaRequest, kModelAllocateTensors);

  const TfLiteTensor* in = g_interpreter->input(0);
  if (in == nullptr || in->type != kTfLiteInt8 || in->dims == nullptr || in->dims->size != 4 ||
      in->dims->data[0] != birdhouse::kModelInputBatch ||
      in->dims->data[1] != birdhouse::kModelInputMels ||
      in->dims->data[2] != birdhouse::kModelInputFrames ||
      in->dims->data[3] != birdhouse::kModelInputChannels ||
      in->bytes != static_cast<size_t>(birdhouse::kModelInputElements)) {
    return Stop(mi::kStageTensors, kModelInputTensor);
  }
  if (!NearlyEqual(in->params.scale, birdhouse::kModelInputScale) ||
      in->params.zero_point != birdhouse::kModelInputZeroPoint) {
    return Stop(mi::kStageTensors, kModelInputQuantization);
  }
  const TfLiteTensor* out = g_interpreter->output(0);
  if (out == nullptr || out->type != kTfLiteInt8 ||
      out->bytes != static_cast<size_t>(birdhouse::kModelOutputElements)) {
    return Stop(mi::kStageTensors, kModelOutputTensor);
  }
  if (!NearlyEqual(out->params.scale, birdhouse::kModelOutputScale) ||
      out->params.zero_point != birdhouse::kModelOutputZeroPoint) {
    return Stop(mi::kStageTensors, kModelOutputQuantization);
  }

  g_guard->Snapshot();
  g_info.arena_used = g_interpreter->arena_used_bytes();
  g_info.input_bytes = in->bytes;
  g_info.input_scale = in->params.scale;
  g_info.input_zero_point = in->params.zero_point;
  g_info.output_scale = out->params.scale;
  g_info.output_zero_point = out->params.zero_point;
  g_diag.stage = mi::kStageReady;
  g_ready = true;
  return kModelOk;
}

ModelStatus LockedStatus() {
  if (g_diag.stage == mi::kStageInvoke) return kModelInvokeFailed;
  if (g_diag.stage == mi::kStageSelfTest) return kModelNotReady;
  return g_diag.status == kModelOk ? kModelNotReady : g_diag.status;
}

void Lock(mi::Stage stage) {
  g_diag.stage = stage;
  g_diag.locked = true;
  if (g_guard != nullptr && g_interpreter != nullptr) g_guard->Snapshot();
  DestroyInterpreter();
}

}  // namespace

const char* ModelStatusName(ModelStatus status) {
  switch (status) {
    case kModelOk: return "OK";
    case kModelBadArgument: return "BAD_ARGUMENT";
    case kModelBadFlatbuffer: return "BAD_FLATBUFFER";
    case kModelSchemaVersion: return "SCHEMA_VERSION";
    case kModelAllocateTensors: return "ALLOCATE_TENSORS";
    case kModelInputTensor: return "INPUT_TENSOR";
    case kModelInputQuantization: return "INPUT_QUANTIZATION";
    case kModelOutputTensor: return "OUTPUT_TENSOR";
    case kModelOutputQuantization: return "OUTPUT_QUANTIZATION";
    case kModelNotReady: return "NOT_READY";
    case kModelInvokeFailed: return "INVOKE_FAILED";
  }
  return "UNKNOWN";
}

ModelStatus ModelInit(const unsigned char* model_data, size_t model_len, uint8_t* arena,
                      size_t arena_size) {
  if (g_diag.attempted) {
    // One bring-up per boot. The arena is not touched again.
    if (g_ready) return kModelOk;
    mi::ModelDiagPrint();
    return LockedStatus();
  }
  g_diag = FreshDiag();
  g_diag.attempted = true;
  g_diag.arena_size = static_cast<unsigned long>(arena_size);
  g_info = ModelInfo();
  g_info.arena_size = arena_size;
  g_last_output = 0;
  g_model = nullptr;
  g_guard = nullptr;
  g_kernels = "none";
  g_init_calls = g_prepare_calls = g_invoke_calls = 0;

  const ModelStatus status = BringUp(model_data, model_len, arena, arena_size);
  g_diag.status = status;
  g_diag.locked = status != kModelOk;
  mi::ModelDiagPrint();
  return status;
}

void ModelDeinit() {
  DestroyInterpreter();
#if defined(BIRDHOUSE_HOST_BUILD)
  // Host tests emulate a reboot with this call (through the runtime's test
  // reset). The firmware never calls it.
  g_diag = FreshDiag();
  g_info = ModelInfo();
  g_model = nullptr;
  g_guard = nullptr;
  g_last_output = 0;
#endif
}

bool ModelReady() { return g_ready && g_interpreter != nullptr; }

int8_t* ModelInput() {
  if (!ModelReady()) return nullptr;
  TfLiteTensor* in = g_interpreter->input(0);
  return in == nullptr ? nullptr : in->data.int8;
}

ModelStatus ModelInvoke() {
  if (!ModelReady()) return kModelNotReady;
  g_invoke_calls = 0;
  const TfLiteStatus status = g_interpreter->Invoke();
  const TfLiteTensor* out = status == kTfLiteOk ? g_interpreter->output(0) : nullptr;
  if (out == nullptr || out->data.int8 == nullptr) {
    if (g_diag.invoke_fail_status == kUnknown) g_diag.invoke_fail_status = static_cast<int>(status);
    Lock(mi::kStageInvoke);
    mi::ModelDiagPrint();
    return kModelInvokeFailed;
  }
  g_last_output = out->data.int8[0];
#if defined(BIRDHOUSE_HOST_BUILD)
  {
    const int skewed = static_cast<int>(g_last_output) + g_test_skew;
    g_last_output = static_cast<int8_t>(skewed < -128 ? -128 : (skewed > 127 ? 127 : skewed));
  }
#endif
  ++g_info.invoke_count;
  ++g_diag.invokes_ok;
  return kModelOk;
}

int8_t ModelOutputQ() { return g_last_output; }

float ModelPBird() {
  return static_cast<float>(static_cast<int>(g_last_output) - birdhouse::kModelOutputZeroPoint) *
         birdhouse::kModelOutputScale;
}

bool ModelIsBird() { return ModelPBird() >= birdhouse::kModelBirdThreshold; }

int ModelBirdThresholdQ() {
  for (int q = -128; q <= 127; ++q) {
    const float p = static_cast<float>(q - birdhouse::kModelOutputZeroPoint) *
                    birdhouse::kModelOutputScale;
    if (p >= birdhouse::kModelBirdThreshold) return q;
  }
  return 128;  // no representable output reaches the threshold
}

const ModelInfo& ModelGetInfo() { return g_info; }

namespace mi {

const Diag& ModelDiag() { return g_diag; }

bool ModelLocked() { return g_diag.locked; }

const char* StageName(Stage stage) {
  switch (stage) {
    case kStageNotRun: return "NOT_RUN";
    case kStageArguments: return "ARGUMENTS";
    case kStageFlatbuffer: return "FLATBUFFER";
    case kStageSchema: return "SCHEMA";
    case kStageOperators: return "OPERATORS";
    case kStageArena: return "ARENA";
    case kStageStart: return "START";
    case kStageNodeInit: return "NODE_INIT";
    case kStagePrepare: return "PREPARE";
    case kStageTempLeak: return "TEMP_LEAK";
    case kStagePlan: return "PLAN";
    case kStageTensors: return "TENSORS";
    case kStageReady: return "READY";
    case kStageInvoke: return "INVOKE";
    case kStageSelfTest: return "SELFTEST";
    case kStageArenaRequest: return "ARENA_REQUEST";
  }
  return "UNKNOWN";
}

const char* RequestName(Request request) {
  switch (request) {
    case kRequestNone: return "NONE";
    case kRequestPersistent: return "PERSISTENT";
    case kRequestTemp: return "TEMP";
    case kRequestHead: return "HEAD";
  }
  return "UNKNOWN";
}

const char* OperatorName(int builtin_code) {
  const int kind = KindOf(builtin_code);
  return kind == kUnknown ? "UNKNOWN" : kContract[kind].name;
}

void ModelDiagPrint() {
  const Diag& d = g_diag;
  bh_port_printf(
      "BIRDHOUSE MODELDIAG stage=%s status=%s locked=%d nodes=%d inits=%d prepares=%d "
      "fail_node=%d fail_op=%s fail_opver=%d fail_status=%d temp_open=%u reset_refused=%u\n",
      StageName(d.stage), ModelStatusName(d.status), d.locked ? 1 : 0, d.nodes, d.inits,
      d.prepares, d.fail_node, OperatorName(d.fail_op), d.fail_op_version, d.fail_status,
      d.temp_open, d.reset_refused);
  bh_port_printf(
      "BIRDHOUSE MODELDIAG arena size=%lu head=%lu tail=%lu free=%lu refused=%s "
      "refused_bytes=%lu refused_align=%lu refused_free=%lu kernels=%s vendor_text=%s\n",
      d.arena_size, d.head_used, d.tail_used, d.free_bytes, RequestName(d.refused),
      d.refused_bytes, d.refused_align, d.refused_free, g_kernels,
#if defined(TF_LITE_STRIP_ERROR_STRINGS)
      "stripped"
#else
      "enabled"
#endif
  );
  if (d.stage == kStageInvoke || d.invoke_fail_node != kUnknown) {
    bh_port_printf(
        "BIRDHOUSE MODELDIAG invoke fail_node=%d fail_op=%s fail_opver=%d fail_status=%d "
        "invokes_ok=%lu\n",
        d.invoke_fail_node, OperatorName(d.invoke_fail_op), d.invoke_fail_op_version,
        d.invoke_fail_status, d.invokes_ok);
  }
  if (d.stage == kStageSelfTest) {
    bh_port_printf("BIRDHOUSE MODELDIAG selftest step=%d abs_diff=%d invokes_ok=%lu\n",
                   d.selftest_step, d.selftest_abs_diff, d.invokes_ok);
  }
}

void ModelLockSelfTest(int step, int abs_diff) {
  if (g_diag.locked) return;  // the first cause is the one that is kept
  g_diag.selftest_step = step;
  g_diag.selftest_abs_diff = abs_diff;
  Lock(kStageSelfTest);
  ModelDiagPrint();
}

#if defined(BIRDHOUSE_HOST_BUILD)
void ModelTestUseVendorKernels(bool vendor, bool release) {
  g_test_vendor_kernels = vendor;
  g_test_release = release;
}
void ModelTestReleased(unsigned* nodes, unsigned* buffers) {
  *nodes = g_test_released_nodes;
  *buffers = g_test_released_buffers;
}
void ModelTestRefuse(Request request, unsigned nth) {
  g_test_refuse = request;
  g_test_refuse_nth = nth;
}
bool ModelTestRefusePending() { return g_test_refuse_nth != 0; }
void ModelTestFailNode(int stage, int node) {
  g_test_fail_stage = stage;
  g_test_fail_node = node;
}
void ModelTestSkewOutput(int delta) { g_test_skew = delta; }
void ModelTestClear() {
  g_test_vendor_kernels = false;
  g_test_release = false;
  g_test_released_nodes = g_test_released_buffers = 0;
  g_test_refuse = kRequestNone;
  g_test_refuse_nth = 0;
  g_test_fail_stage = g_test_fail_node = -1;
  g_test_skew = 0;
}
#endif

}  // namespace mi
}  // namespace bh
