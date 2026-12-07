// Model-init recovery profile: registrations for the three operators that the
// vendor ARC build routes to its MLI kernel variants.
//
// Why not the vendor variants (both found with the vendor sources, see
// docs/research/birdhouse_v1_model_init_fable52_20261207/ROOT_CAUSE_AND_FIX.md):
//   1. the vendor ARC DEPTHWISE_CONV_2D Prepare leaves its temporary tensors
//      allocated, which makes AllocateTensors fail (observed on the board);
//   2. with that repaired, the vendor slicing for the first depthwise node
//      copies an 11-row input slice (33000 bytes) into the 32456 bytes left in
//      the 32 KiB X scratch bank (reproduced on the host; never reached on the
//      board).
//
// The registrations below do what the SDK's own portable kernels do: operator
// data and Prepare come from the SDK's shared conv/depthwise/fully-connected
// helpers, the arithmetic is the SDK's reference integer implementation. They
// accept exactly what the frozen model contains (INT8 activations and weights,
// INT32 bias, three inputs, no dilation) and fail closed on anything else. No
// MLI function and no XY scratch memory is used.
#ifndef BIRDHOUSE_HIMAX_MODEL_INIT_MI_KERNELS_H_
#define BIRDHOUSE_HIMAX_MODEL_INIT_MI_KERNELS_H_

#include "edge-impulse-sdk/tensorflow/lite/c/common.h"

namespace bh {
namespace mi {

TfLiteRegistration ReferenceConv2D();
TfLiteRegistration ReferenceDepthwiseConv2D();
TfLiteRegistration ReferenceFullyConnected();

}  // namespace mi
}  // namespace bh

#endif  // BIRDHOUSE_HIMAX_MODEL_INIT_MI_KERNELS_H_
