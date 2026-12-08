#ifndef BIRDHOUSE_MODEL_RECOVERY_TEMPS_H_
#define BIRDHOUSE_MODEL_RECOVERY_TEMPS_H_
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_context.h"

namespace recovery {
// Four temporary tensor descriptors belong to each depthwise Prepare scope.
// The SDK releases affine metadata along with each descriptor.
struct DepthwiseTemps {
  tflite::MicroContext* context;
  TfLiteTensor* tensors[4];
  ~DepthwiseTemps() {
    for (TfLiteTensor* tensor : tensors) {
      if (tensor) context->DeallocateTempTfLiteTensor(tensor);
    }
  }
};
}
#endif
