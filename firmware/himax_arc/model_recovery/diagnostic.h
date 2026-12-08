#ifndef BIRDHOUSE_MODEL_RECOVERY_DIAGNOSTIC_H_
#define BIRDHOUSE_MODEL_RECOVERY_DIAGNOSTIC_H_

#include <cstddef>
#include <cstdarg>
namespace tflite { class Model; class SingleArenaBufferAllocator; }

namespace recovery {
// Called only by the selected interpreter, allocator and model wrapper.
void Begin(const tflite::Model* model);
void Bind(tflite::SingleArenaBufferAllocator* arena);
void Stage(const char* stage, int node = -1);
void Error(const char* reason, int bytes = -1, int alignment = -1, int detail = -1);
void KernelMessage(const char* format, va_list args);
void Scratch(size_t bytes);
void Registrations(const int (&status)[5]);
bool End(int status);
void Print();
void BeginFixture();
void InvokeError(int node, int status);
void EndFixture();
}
#endif
