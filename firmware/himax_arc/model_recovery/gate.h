#ifndef BIRDHOUSE_MODEL_RECOVERY_GATE_H_
#define BIRDHOUSE_MODEL_RECOVERY_GATE_H_
namespace recovery {
bool Handle(const char* line);
#ifdef BIRDHOUSE_HOST_BUILD
void ResetTestGate();
#endif
}
#endif
