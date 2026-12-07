// PDM safety layer of the boot-first application.
//
// The prebuilt driver has two hazards on its start/error paths:
//   P4  io_pdm_rx_open() waits for the PDM ready bit with no limit, and the
//       audio library's error callback calls it again from interrupt context.
//   P1  the audio library's receive callback re-arms DMA before the
//       application sees the interrupt, also for a completion that is still
//       pending when the transfer is stopped.
// This layer, using only link-time interposition between vendor objects:
//   * replaces io_pdm_rx_open() with the same register/interrupt sequence and a
//     bounded ready wait; on expiry it returns an error and the vendor HAL runs
//     its own teardown;
//   * registers its own callbacks instead of the vendor ones, so the reopening
//     error callback is never installed, and the vendor receive callback (which
//     re-arms) runs only while a transfer is neither stopped nor failed.
// A software limit cannot rescue a bus access that never completes; no claim is
// made about that case.
#ifndef BIRDHOUSE_HIMAX_BF_PDM_GUARD_H_
#define BIRDHOUSE_HIMAX_BF_PDM_GUARD_H_

#include <cstdint>

namespace bf {

constexpr uint32_t kPdmReadyPollLimit = 4000000u;
constexpr uint32_t kPdmReadyTickLimit = 40000000u;  // 100 ms of TIMER_1 at 400 MHz

enum PdmStatus {
  kPdmNeverInitialized = 0,
  kPdmReady = 1,
  kPdmTableMismatch = 2,   // driver data is not what was reviewed; not touched
  kPdmReadyTimeout = 3,    // ready bit did not appear within the limits
  kPdmInitFailed = 4,      // audio library reported an error
  kPdmGuardMissing = 5,    // interposition did not take effect
  kPdmErrorInterrupt = 6,  // PDM/DMA error interrupt during initialisation
};

struct PdmReport {
  PdmStatus status;
  int audio_rc;
  uint32_t open_calls;
  uint32_t register_calls;
  uint32_t ready_polls;
  uint32_t ready_ticks;
  uint32_t ready_word;
  uint32_t ready_timeout;
  volatile uint32_t error_events;
  volatile uint32_t suppressed_rx;
};

// Performs the single PDM initialisation of this boot. Later calls only return
// the stored status. Main context.
PdmStatus PdmInitOnce();
// Ready and no error interrupt since.
bool PdmUsable();
const PdmReport& PdmGetReport();
const char* PdmStatusName(PdmStatus status);

#if defined(BIRDHOUSE_HOST_BUILD)
void PdmTestReset();
#endif

}  // namespace bf

#endif  // BIRDHOUSE_HIMAX_BF_PDM_GUARD_H_
