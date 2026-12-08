#include "firmware/himax_arc/model_recovery/diagnostic.h"
#include <cstring>
#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "edge-impulse-sdk/tensorflow/lite/micro/single_arena_buffer_allocator.h"
#include "edge-impulse-sdk/tensorflow/lite/schema/schema_generated.h"
#include "edge-impulse-sdk/tensorflow/lite/schema/schema_generated_full.h"

namespace recovery {
namespace {
struct Report {
  const char* stage;
  const char* error;
  int node, bytes, alignment, detail;
  int head, tail, available16;
  unsigned scratch_count, scratch_max;
  char expression[64];
  int line;
  bool clipped;
  int status, registration[5];
};
Report report;
const tflite::Model* graph;
tflite::SingleArenaBufferAllocator* allocator;
bool active;

void Snapshot() {
  if (!allocator) return;
  report.head = allocator->GetNonPersistentUsedBytes();
  report.tail = allocator->GetPersistentUsedBytes();
  report.available16 = allocator->GetAvailableMemory(16);
}
}

void Begin(const tflite::Model* model) {
  graph = model;
  allocator = nullptr;
  report = {};
  report.stage = "RESOLVER";
  report.node = report.bytes = report.alignment = report.detail = -1;
  report.head = report.tail = report.available16 = -1;
  active = true;
}

void Bind(tflite::SingleArenaBufferAllocator* arena) {
  if (active) allocator = arena;
}

void Stage(const char* stage, int node) {
  if (active && !report.error) {
    report.stage = stage;
    report.node = node;
  }
}

void Error(const char* reason, int bytes, int alignment, int detail) {
  if (!active || report.error) return;
  report.error = reason;
  report.bytes = bytes;
  report.alignment = alignment;
  report.detail = detail;
  Snapshot();
}

void KernelMessage(const char* format, va_list args) {
  // Common.h ENSURE formats carry a source path, line and static expression.
  // Never emit paths, pointers or an unchecked format string.
  if (!active || report.line || std::strncmp(format, "%s:%d %s", 8) != 0) return;
  va_list copy;
  va_copy(copy, args);
  (void)va_arg(copy, const char*);
  report.line = va_arg(copy, int);
  const char* expr = va_arg(copy, const char*);
  va_end(copy);
  size_t i = 0;
  while (i + 1 < sizeof(report.expression) && expr[i]) {
    const char c = expr[i];
    report.expression[i++] = c >= 32 && c <= 126 ? c : '?';
  }
  report.clipped = expr[i] != 0;
  report.expression[i] = 0;
}

void Scratch(size_t bytes) {
  if (!active || report.error) return;
  ++report.scratch_count;
  if (bytes > report.scratch_max) report.scratch_max = bytes;
}

void Registrations(const int (&status)[5]) {
  for (int i = 0; i < 5; ++i) report.registration[i] = status[i];
}

bool End(int status) {
  report.status = status;
  if (!report.error) {
    if (status != 0) Error("SDK_STATUS");
    else { Stage("ALLOCATED"); Snapshot(); }
  }
  active = false;
  allocator = nullptr;
  return status == 0 && !report.error;
}

void Print() {
  const char* op = "NA";
  int version = -1;
  if (graph && report.node >= 0) {
    const auto* ops = graph->subgraphs()->Get(0)->operators();
    if (static_cast<unsigned>(report.node) < ops->size()) {
      const auto index = ops->Get(report.node)->opcode_index();
      if (index < graph->operator_codes()->size()) {
        const auto* code = graph->operator_codes()->Get(index);
        op = tflite::EnumNameBuiltinOperator(code->builtin_code());
        version = code->version();
      }
    }
  }
  bh_port_printf("BIRDHOUSE ALLOC stage=%s node=%d op=%s version=%d rc=%d reason=%s detail=%d\n",
                 report.stage, report.node, op, version, report.status,
                 report.error ? report.error : "NONE", report.detail);
  bh_port_printf("BIRDHOUSE ARENA head_temp=%d tail=%d available16=%d request=%d align=%d scratch_requests=%u scratch_max=%u\n",
                 report.head, report.tail, report.available16, report.bytes, report.alignment,
                 report.scratch_count, report.scratch_max);
  if (report.line) bh_port_printf("BIRDHOUSE KERNEL line=%d expression=%s clipped=%d\n",
                                  report.line, report.expression, report.clipped);
  bh_port_printf("BIRDHOUSE RESOLVER conv=%d depthwise=%d mean=%d fc=%d logistic=%d\n",
                 report.registration[0], report.registration[1], report.registration[2],
                 report.registration[3], report.registration[4]);
#ifndef BIRDHOUSE_HOST_BUILD
  bh_port_printf("BIRDHOUSE BACKEND conv=ARC_MLI depthwise=ARC_MLI fc=ARC_MLI mean=TFLM logistic=TFLM\n");
#endif
}
void BeginFixture() {
  active = true;
  report.line = 0;
  report.error = nullptr;
  report.head = report.tail = report.available16 = -1;
}

void InvokeError(int node, int status) {
  if (!active) return;
  Stage("INVOKE", node);
  Error("KERNEL_INVOKE", -1, -1, status);
  report.status = status;
}

void EndFixture() {
  active = false;
  if (report.error) Print();
}
}
