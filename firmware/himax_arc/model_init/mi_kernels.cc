#include "firmware/himax_arc/model_init/mi_kernels.h"

#include <cstring>

#include "edge-impulse-sdk/tensorflow/lite/c/builtin_op_data.h"
#include "edge-impulse-sdk/tensorflow/lite/kernels/internal/reference/integer_ops/conv.h"
#include "edge-impulse-sdk/tensorflow/lite/kernels/internal/reference/integer_ops/depthwise_conv.h"
#include "edge-impulse-sdk/tensorflow/lite/kernels/internal/reference/integer_ops/fully_connected.h"
#include "edge-impulse-sdk/tensorflow/lite/kernels/kernel_util.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/kernels/conv.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/kernels/depthwise_conv.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/kernels/fully_connected.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/kernels/kernel_util.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/micro_context.h"

namespace bh {
namespace mi {
namespace {

// Tensor positions of all three operators.
const int kInput = 0;
const int kWeights = 1;
const int kBias = 2;
const int kOutput = 0;

struct Operands {
  const TfLiteEvalTensor* input;
  const TfLiteEvalTensor* weights;
  const TfLiteEvalTensor* bias;
  TfLiteEvalTensor* output;
};

bool RankIn(const TfLiteEvalTensor* tensor, int low, int high) {
  return tensor != nullptr && tensor->dims != nullptr && tensor->dims->size >= low &&
         tensor->dims->size <= high;
}

// The operands of the node if they are what the frozen model has: three
// inputs, one output, INT8 / INT8 / INT32 -> INT8, and the ranks of the frozen
// graph (convolutions 4-4-1 -> 4, fully connected up to 4, 2, 1 -> 2). The SDK
// code below copies a shape into a fixed array of five entries and indexes
// dimensions by position without a check.
bool GetOperands(TfLiteContext* context, const TfLiteNode* node, bool convolution, Operands* out) {
  if (node == nullptr || node->user_data == nullptr || node->builtin_data == nullptr ||
      node->inputs == nullptr || node->outputs == nullptr || node->inputs->size != 3 ||
      node->outputs->size != 1) {
    return false;
  }
  for (int i = 0; i < 3; ++i) {
    if (node->inputs->data[i] < 0) return false;  // an omitted optional tensor
  }
  out->input = tflite::micro::GetEvalInput(context, node, kInput);
  out->weights = tflite::micro::GetEvalInput(context, node, kWeights);
  out->bias = tflite::micro::GetEvalInput(context, node, kBias);
  out->output = tflite::micro::GetEvalOutput(context, node, kOutput);
  const int spatial = convolution ? 4 : 2;
  return RankIn(out->input, convolution ? 4 : 1, 4) && RankIn(out->weights, spatial, spatial) &&
         RankIn(out->bias, 1, 1) && RankIn(out->output, spatial, spatial) &&
         out->input->type == kTfLiteInt8 && out->weights->type == kTfLiteInt8 &&
         out->bias->type == kTfLiteInt32 && out->output->type == kTfLiteInt8;
}

// Same, and every tensor has its storage (true from the end of bring-up on).
bool GetOperandsWithData(TfLiteContext* context, const TfLiteNode* node, bool convolution,
                         Operands* out) {
  return GetOperands(context, node, convolution, out) && out->input->data.raw != nullptr &&
         out->weights->data.raw != nullptr && out->bias->data.raw != nullptr &&
         out->output->data.raw != nullptr;
}

void* AllocateZeroed(TfLiteContext* context, size_t bytes) {
  void* data = context->AllocatePersistentBuffer(context, bytes);
  if (data != nullptr) std::memset(data, 0, bytes);
  return data;
}

// --- CONV_2D ------------------------------------------------------------------
void* ConvInit(TfLiteContext* context, const char*, size_t) {
  return AllocateZeroed(context, sizeof(tflite::OpDataConv));
}

TfLiteStatus ConvPrepare(TfLiteContext* context, TfLiteNode* node) {
  Operands t;
  if (!GetOperands(context, node, true, &t)) return kTfLiteError;
  const auto& params = *static_cast<const TfLiteConvParams*>(node->builtin_data);
  if (params.dilation_height_factor != 1 || params.dilation_width_factor != 1) return kTfLiteError;
  return tflite::ConvPrepare(context, node);
}

TfLiteStatus ConvEval(TfLiteContext* context, TfLiteNode* node) {
  Operands t;
  if (!GetOperandsWithData(context, node, true, &t)) return kTfLiteError;
  const auto& params = *static_cast<const TfLiteConvParams*>(node->builtin_data);
  const auto& data = *static_cast<const tflite::OpDataConv*>(node->user_data);
  if (data.per_channel_output_multiplier == nullptr || data.per_channel_output_shift == nullptr) {
    return kTfLiteError;
  }
  tflite::reference_integer_ops::ConvPerChannel(
      tflite::ConvParamsQuantized(params, data), data.per_channel_output_multiplier,
      data.per_channel_output_shift, tflite::micro::GetTensorShape(t.input),
      tflite::micro::GetTensorData<int8_t>(t.input), tflite::micro::GetTensorShape(t.weights),
      tflite::micro::GetTensorData<int8_t>(t.weights), tflite::micro::GetTensorShape(t.bias),
      tflite::micro::GetTensorData<int32_t>(t.bias), tflite::micro::GetTensorShape(t.output),
      tflite::micro::GetTensorData<int8_t>(t.output));
  return kTfLiteOk;
}

// --- DEPTHWISE_CONV_2D ----------------------------------------------------------
void* DepthwiseInit(TfLiteContext* context, const char*, size_t) {
  return AllocateZeroed(context, sizeof(tflite::OpDataConv));
}

TfLiteStatus DepthwisePrepare(TfLiteContext* context, TfLiteNode* node) {
  Operands t;
  if (!GetOperands(context, node, true, &t)) return kTfLiteError;
  const auto& params = *static_cast<const TfLiteDepthwiseConvParams*>(node->builtin_data);
  if (params.dilation_height_factor != 1 || params.dilation_width_factor != 1) return kTfLiteError;
  return tflite::DepthwiseConvPrepare(context, node);
}

TfLiteStatus DepthwiseEval(TfLiteContext* context, TfLiteNode* node) {
  Operands t;
  if (!GetOperandsWithData(context, node, true, &t)) return kTfLiteError;
  const auto& params = *static_cast<const TfLiteDepthwiseConvParams*>(node->builtin_data);
  const auto& data = *static_cast<const tflite::OpDataConv*>(node->user_data);
  if (data.per_channel_output_multiplier == nullptr || data.per_channel_output_shift == nullptr) {
    return kTfLiteError;
  }
  tflite::reference_integer_ops::DepthwiseConvPerChannel(
      tflite::DepthwiseConvParamsQuantized(params, data), data.per_channel_output_multiplier,
      data.per_channel_output_shift, tflite::micro::GetTensorShape(t.input),
      tflite::micro::GetTensorData<int8_t>(t.input), tflite::micro::GetTensorShape(t.weights),
      tflite::micro::GetTensorData<int8_t>(t.weights), tflite::micro::GetTensorShape(t.bias),
      tflite::micro::GetTensorData<int32_t>(t.bias), tflite::micro::GetTensorShape(t.output),
      tflite::micro::GetTensorData<int8_t>(t.output));
  return kTfLiteOk;
}

// --- FULLY_CONNECTED ------------------------------------------------------------
void* FullyConnectedInit(TfLiteContext* context, const char*, size_t) {
  return AllocateZeroed(context, sizeof(tflite::OpDataFullyConnected));
}

TfLiteStatus FullyConnectedPrepare(TfLiteContext* context, TfLiteNode* node) {
  Operands t;
  if (!GetOperands(context, node, false, &t)) return kTfLiteError;
  auto* data = static_cast<tflite::OpDataFullyConnected*>(node->user_data);
  const auto* params = static_cast<const TfLiteFullyConnectedParams*>(node->builtin_data);
  tflite::MicroContext* micro = tflite::GetMicroContext(context);
  TfLiteTensor* input = micro->AllocateTempInputTensor(node, kInput);
  TfLiteTensor* weights = micro->AllocateTempInputTensor(node, kWeights);
  TfLiteTensor* bias = micro->AllocateTempInputTensor(node, kBias);
  TfLiteTensor* output = micro->AllocateTempOutputTensor(node, kOutput);
  TfLiteStatus status = kTfLiteError;
  if (input != nullptr && weights != nullptr && bias != nullptr && output != nullptr) {
    status = tflite::CalculateOpDataFullyConnected(context, params->activation, input->type, input,
                                                   weights, bias, output, data);
  }
  // Every temporary tensor goes back on every path.
  if (output != nullptr) micro->DeallocateTempTfLiteTensor(output);
  if (bias != nullptr) micro->DeallocateTempTfLiteTensor(bias);
  if (weights != nullptr) micro->DeallocateTempTfLiteTensor(weights);
  if (input != nullptr) micro->DeallocateTempTfLiteTensor(input);
  return status;
}

TfLiteStatus FullyConnectedEval(TfLiteContext* context, TfLiteNode* node) {
  Operands t;
  if (!GetOperandsWithData(context, node, false, &t)) return kTfLiteError;
  const auto& data = *static_cast<const tflite::OpDataFullyConnected*>(node->user_data);
  tflite::reference_integer_ops::FullyConnected(
      tflite::FullyConnectedParamsQuantized(data), tflite::micro::GetTensorShape(t.input),
      tflite::micro::GetTensorData<int8_t>(t.input), tflite::micro::GetTensorShape(t.weights),
      tflite::micro::GetTensorData<int8_t>(t.weights), tflite::micro::GetTensorShape(t.bias),
      tflite::micro::GetTensorData<int32_t>(t.bias), tflite::micro::GetTensorShape(t.output),
      tflite::micro::GetTensorData<int8_t>(t.output));
  return kTfLiteOk;
}

}  // namespace

TfLiteRegistration ReferenceConv2D() {
  return tflite::micro::RegisterOp(ConvInit, ConvPrepare, ConvEval);
}

TfLiteRegistration ReferenceDepthwiseConv2D() {
  return tflite::micro::RegisterOp(DepthwiseInit, DepthwisePrepare, DepthwiseEval);
}

TfLiteRegistration ReferenceFullyConnected() {
  return tflite::micro::RegisterOp(FullyConnectedInit, FullyConnectedPrepare, FullyConnectedEval);
}

}  // namespace mi
}  // namespace bh
