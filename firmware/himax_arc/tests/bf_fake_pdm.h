// Host model of what bf_pdm_guard.cc touches: the prebuilt PDM driver table and
// registers, interrupt installation, and the vendor initialisation chain
//   hx_lib_audio_init -> hx_drv_pdm_init -> io_pdm_rx_open (wrapped)
//                     -> hx_drv_pdm_register_cb (wrapped)
// as read from the disassembly of the linked libraries, including the HAL's
// call to io_pdm_rx_close() when open reports an error. The DMA/ring side is
// the existing fake_aud model. This is a behavioural model, not hardware.
#ifndef BIRDHOUSE_HIMAX_TESTS_BF_FAKE_PDM_H_
#define BIRDHOUSE_HIMAX_TESTS_BF_FAKE_PDM_H_

#include <cstdint>
#include <string>
#include <vector>

#include "firmware/himax_arc/boot_first/bf_pdm_vendor.h"
#include "firmware/himax_arc/tests/fake_aud_lib.h"

#define AR_IO_PDM_RX0_PDM_EN 0x8001b000u
#define IO_PDM_RX0_CH 1
#define IO_PDM_RX0_DMA 4
#define IO_PDM_RX0_INT_RX_AVAIL 69
#define IO_PDM_RX0_INT_ERR 70
#define IO_PDM_RX0_INT_CLP 71

typedef void (*PDM_ISR_CB)(uint32_t int_status);
typedef enum PDM_ERROR_S {
  PDM_NO_ERROR = 0,
  PDM_ERROR_INVALID_PARAMETERS = 4,
} PDM_ERROR_E;
typedef struct pdm_dev_info {
  uint16_t pdm_cfg[6];
  PDM_ISR_CB pdm_rx_cb;
  PDM_ISR_CB pdm_err_cb;
  PDM_ISR_CB pdm_clip_cb;
} PDM_DEV_INFO;
typedef enum AUDIO_IF_S { AUDIO_IF_PDM = 0 } AUDIO_IF_E;

extern "C" {
void hx_lib_audio_set_if(uint32_t aud_if);
AUDIO_ERROR_E hx_lib_audio_init(void);
}

uint32_t _arc_aux_read(uint32_t address);
void _arc_aux_write(uint32_t address, uint32_t value);
int int_handler_install(uint32_t vector, void (*handler)(void*));
int int_enable(uint32_t vector);
uint32_t fake_pdm_ticks();
#define BF_TICKS() fake_pdm_ticks()

namespace fake_pdm {

const uint32_t kNever = 0xFFFFFFFFu;

struct Options {
  uint32_t ready_on_read;  // 1 = first read shows ready; kNever = stuck
  uint32_t tick_step;      // TIMER_1 advance per read; 0 = stopped timer
  bool fail_after_open;    // audio library error after a successful open
  bool bypass_register_wrapper;  // models a build where --wrap did not apply
  bool error_irq_during_open;
  bool error_irq_after_register;
};

struct Counters {
  uint32_t audio_inits;
  uint32_t closes;
  uint32_t vendor_rx;   // vendor receive callback: this one re-arms DMA
  uint32_t vendor_err;  // vendor error callback: this one reopens the driver
  uint32_t enable_writes;
  uint32_t ready_reads;
};

void Reset();
Options& options();
const Counters& counters();
// Ordered record of interrupt installs/enables and register writes.
const std::vector<std::string>& trace();
// What pdm_rx0_rx_ISR / pdm_rx0_err_ISR do with the registered callbacks.
void DmaInterrupt();
void ErrorInterrupt();

}  // namespace fake_pdm

#endif  // BIRDHOUSE_HIMAX_TESTS_BF_FAKE_PDM_H_
