// Model-init recovery profile: diagnostics and lock state of the guarded model
// wrapper (mi_model.cc), which implements birdhouse/bh_model.h for this profile.
//
// On the board the earlier build failed in AllocateTensors without a message:
// the vendor ARC kernel for DEPTHWISE_CONV_2D keeps temporary tensors allocated
// at the end of Prepare, the interpreter then skips its per-node bookkeeping,
// and the vendor build compiles all error text out. The guard makes each stage
// of bring-up observable and stops at the first one that fails. See
// docs/research/birdhouse_v1_model_init_fable52_20261207/ROOT_CAUSE_AND_FIX.md.
#ifndef BIRDHOUSE_HIMAX_MODEL_INIT_MI_MODEL_H_
#define BIRDHOUSE_HIMAX_MODEL_INIT_MI_MODEL_H_

#include <cstddef>
#include <cstdint>

#include "firmware/himax_arc/birdhouse/bh_model.h"

namespace bh {
namespace mi {

// Where model bring-up stopped, or what locked the model afterwards.
enum Stage {
  kStageNotRun = 0,
  kStageArguments = 1,   // null model/arena or zero size
  kStageFlatbuffer = 2,  // not a TFL3 flatbuffer
  kStageSchema = 3,      // schema version differs from the runtime
  kStageOperators = 4,   // operator, operator version or node count outside the frozen contract
  kStageArena = 5,       // arena smaller than the guard's minimum; the SDK is not started
  kStageStart = 6,       // tensor/node tables or operator parameters; before any kernel Init
  kStageNodeInit = 7,    // a kernel Init returned no operator data
  kStagePrepare = 8,     // a kernel Prepare returned an error
  kStageTempLeak = 9,    // a kernel returned from Prepare with temporary buffers still allocated
  kStagePlan = 10,       // every node prepared; memory plan or final tensor allocation failed
  kStageTensors = 11,    // input/output tensor differs from the frozen contract
  kStageReady = 12,
  kStageInvoke = 13,     // a kernel failed during Invoke after a successful bring-up
  kStageSelfTest = 14,   // self-test output differed from the frozen expectation
  // The arena refused a request and the SDK carried on (it does not check its
  // per-node bookkeeping). Noticed before the Prepare of fail_node, or after
  // the last node when fail_node is unknown.
  kStageArenaRequest = 15,
};

// Arena request classes seen by the guard.
enum Request {
  kRequestNone = 0,
  kRequestPersistent = 1,  // tail: operator data, tensor tables, interpreter objects
  kRequestTemp = 2,        // temporary: Prepare-time tensors, planner work area
  kRequestHead = 3,        // head: scratch request table and planned activations
};

const int kUnknown = -1;

struct Diag {
  Stage stage;
  ModelStatus status;  // result of the one bring-up attempt (kModelOk when it succeeded)
  bool attempted;      // ModelInit ran in this boot
  bool locked;         // no further bring-up or inference in this boot

  int nodes;     // operators in the model; kUnknown before the flatbuffer is accepted
  int inits;     // kernel Init calls that returned
  int prepares;  // kernel Prepare calls that returned kTfLiteOk with a clean temp state

  // First failing node. kUnknown where the stage has no node (or it cannot be told).
  int fail_node;
  int fail_op;          // tflite::BuiltinOperator value
  int fail_op_version;  // from the model's operator code table
  int fail_status;      // TfLiteStatus of the kernel; kUnknown when no kernel returned one

  unsigned temp_open;      // temporary buffers still allocated when bring-up stopped
  unsigned reset_refused;  // temporary-area resets the arena refused (0 on a clean bring-up)

  // First arena request that was refused. kRequestNone = none seen.
  Request refused;
  unsigned long refused_bytes;
  unsigned long refused_align;
  unsigned long refused_free;  // bytes between temporary area and tail at that moment

  // Arena when bring-up stopped (success or failure). Zero before the arena exists.
  unsigned long arena_size;
  unsigned long head_used;
  unsigned long tail_used;
  unsigned long free_bytes;

  // Inference.
  unsigned long invokes_ok;
  int invoke_fail_node;
  int invoke_fail_op;
  int invoke_fail_op_version;
  int invoke_fail_status;

  // Self-test lock (kStageSelfTest).
  int selftest_step;  // kUnknown when the whole sequence was judged
  int selftest_abs_diff;
};

const Diag& ModelDiag();
const char* StageName(Stage stage);
const char* RequestName(Request request);
// Name for a tflite::BuiltinOperator value of the frozen model, else "UNKNOWN".
const char* OperatorName(int builtin_code);

// True once bring-up failed, a kernel failed during Invoke, or the self-test
// gate rejected the output. Cleared only by a reboot.
bool ModelLocked();

// Prints the retained state as "BIRDHOUSE MODELDIAG ..." lines through
// bh_port_printf. Main context only; reads state, starts nothing.
void ModelDiagPrint();

// Self-test gate verdict: the model is not usable for the rest of this boot.
// `step` is 1..8, or kUnknown when the sequence as a whole was judged.
void ModelLockSelfTest(int step, int abs_diff);

#if defined(BIRDHOUSE_HOST_BUILD)
// Host tests only. ModelDeinit() emulates a reboot (clears the one-attempt
// latch and the lock); the firmware has no caller for it.
//
// Host analysis of the vendor kernels: with `vendor` true the next bring-up
// registers the SDK's own CONV_2D / DEPTHWISE_CONV_2D / FULLY_CONNECTED kernels
// (the ARC MLI variants when the tests are built with BACKEND=arcmock) instead
// of mi_kernels.cc. With `release` also true, temporary buffers a depthwise
// Prepare leaves behind are handed back so that the analysis can go on past the
// first vendor defect. The firmware has neither switch.
void ModelTestUseVendorKernels(bool vendor, bool release);
void ModelTestReleased(unsigned* nodes, unsigned* buffers);
// Fault injection: refuse the `nth` (1-based) arena request of one class during
// the next bring-up. nth == 0 disables.
void ModelTestRefuse(Request request, unsigned nth);
// True while the request selected by ModelTestRefuse has not been reached.
bool ModelTestRefusePending();
// Fault injection: the kernel of node `node` reports an error from Prepare
// (stage 0), returns no data from Init (stage 1), fails in Invoke (stage 2) or
// leaves one temporary buffer allocated after a successful Prepare (stage 3).
// node < 0 disables.
void ModelTestFailNode(int stage, int node);
// Fault injection: adds `delta` to the raw output of every later Invoke
// (saturating), as a kernel with different arithmetic would.
void ModelTestSkewOutput(int delta);
// Clears every control above.
void ModelTestClear();
#endif

}  // namespace mi
}  // namespace bh

#endif  // BIRDHOUSE_HIMAX_MODEL_INIT_MI_MODEL_H_
