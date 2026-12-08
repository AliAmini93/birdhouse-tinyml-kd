// A/B control. The original ModelInit, graph and planner run unchanged.
// Only the depthwise translation unit differs between the two executables.
#include <cstdlib>
#include <cstring>
#include "firmware/himax_arc/tests/bh_test.h"
#include "firmware/himax_arc/birdhouse/bh_model.h"
#include "firmware/model/student_final_int8_model_data.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_allocator.h"
extern "C" __attribute__((used)) void mr_mli_eval_forbidden() { std::abort(); }

// Old Prepare leaves a broken invariant. Stop the negative control where the
// original SDK first reports it, before the graph discards the return value.
#ifdef CHECK_OLD_CLEANUP
extern "C" TfLiteStatus real_cleanup(tflite::MicroAllocator*, int)
    asm("__real__ZN6tflite14MicroAllocator28FinishPrepareNodeAllocationsEi");
extern "C" TfLiteStatus observe_cleanup(tflite::MicroAllocator*, int)
    asm("__wrap__ZN6tflite14MicroAllocator28FinishPrepareNodeAllocationsEi");
extern "C" TfLiteStatus observe_cleanup(tflite::MicroAllocator* allocator, int node) {
  const TfLiteStatus result = real_cleanup(allocator, node);
  if (node == 0) BH_CHECK(result == kTfLiteOk);
  if (node == 1) {
    BH_CHECK(result == kTfLiteError);
    BH_CHECK(!allocator->IsAllTempDeallocated());
    std::exit(bh_test::Finish("original_cleanup"));
  }
  return result;
}
#endif

int main(int argc, char** argv) {
  alignas(16) static uint8_t arena[262144];
  const bool fixed = argc == 2 && std::strcmp(argv[1], "fixed") == 0;
  auto status = bh::ModelInit(birdhouse::g_student_final_int8_model_data,
                              birdhouse::g_student_final_int8_model_data_len, arena, sizeof(arena));
#ifdef CHECK_OLD_CLEANUP
  BH_CHECK(false && "original graph must encounter the node 1 cleanup witness");
#endif
  BH_CHECK(status == (fixed ? bh::kModelOk : bh::kModelAllocateTensors));
  BH_CHECK(bh::ModelReady() == fixed);
  BH_CHECK(bh::ModelGetInfo().invoke_count == 0);
  std::printf("Original AllocateTensors(true) status=%s bytes_after_success=%zu\n",
              bh::ModelStatusName(status), bh::ModelGetInfo().arena_used);
  bh::ModelDeinit();
  return bh_test::Finish("prepare_ab");
}
