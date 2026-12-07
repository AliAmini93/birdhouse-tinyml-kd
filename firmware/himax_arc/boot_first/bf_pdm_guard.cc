#include "firmware/himax_arc/boot_first/bf_pdm_guard.h"

#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/himax_arc/boot_first/bf_pdm_vendor.h"

#if defined(BIRDHOUSE_HOST_BUILD)
#include "firmware/himax_arc/tests/bf_fake_pdm.h"
#define BF_ADDR32(p) static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p))
#else
#include <cstddef>
extern "C" {
#include "arc/arc.h"
#include "arc/arc_builtin.h"
#include "arc/arc_exception.h"
#include "apexextensions.h"
#include "io_config.h"
#include "aud_lib.h"
#include "hx_drv_pdm_rx.h"
}
#define BF_ADDR32(p) static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p))
#define BF_TICKS() _arc_aux_read(AUX_TIMER1_CNT)
static_assert(sizeof(BfPdmRxDev) == 0x4c, "vendor device table layout");
static_assert(offsetof(BfPdmRxDev, queued) == 0x24 && offsetof(BfPdmRxDev, descriptors) == 0x2c,
              "vendor device table layout");
static_assert(offsetof(BfPdmRxDev, rx_cb) == 0x30 && offsetof(BfPdmRxDev, irq_rx) == 0x3c &&
                  offsetof(BfPdmRxDev, rx_isr) == 0x40,
              "vendor device table layout");
static_assert(IO_PDM_RX0_DMA == 4 && IO_PDM_RX0_INT_RX_AVAIL == 69 && IO_PDM_RX0_INT_ERR == 70 &&
                  IO_PDM_RX0_INT_CLP == 71 && IO_PDM_RX0_CH == 1,
              "board PDM mapping changed; re-review the replacement open");
static_assert(AR_IO_PDM_RX0_PDM_EN == 0x8001b000, "PDM register base changed");
static_assert(AR_IO_PDM_RX0_RXDMA == AR_IO_PDM_RX0_PDM_EN + 0x1c0, "PDM DMA register offset changed");
#endif

extern "C" {
uint32_t __wrap_io_pdm_rx_open(uint32_t dev_id);
PDM_ERROR_E __real_hx_drv_pdm_register_cb(PDM_DEV_INFO* info);
PDM_ERROR_E __wrap_hx_drv_pdm_register_cb(PDM_DEV_INFO* info);
}

namespace bf {
namespace {

PdmReport g_report = {};
PDM_ISR_CB g_vendor_rx = nullptr;

// uDMA vectors are the channel number plus these offsets in the vendor code.
const uint32_t kDmaDoneVectorBase = 20;
const uint32_t kDmaErrorVectorBase = 36;
const uint32_t kRxDmaRegisterOffset = 0x1c0;
const uint32_t kReadyBit = 1u << 1;

bool TableMatches() {
  const BfPdmRxDev& d = pdm_rx_devs[0];
  return d.base == AR_IO_PDM_RX0_PDM_EN && d.id == 0 && d.channels == IO_PDM_RX0_CH &&
         d.dma == IO_PDM_RX0_DMA && d.irq_rx == IO_PDM_RX0_INT_RX_AVAIL &&
         d.irq_err == IO_PDM_RX0_INT_ERR && d.irq_clip == IO_PDM_RX0_INT_CLP &&
         d.rx_isr == pdm_rx0_rx_ISR && d.err_isr == pdm_rx0_err_ISR &&
         d.clip_isr == pdm_rx0_clip_ISR;
}

// Interrupt context, from pdm_rx0_rx_ISR.
void RxGuard(uint32_t status) {
  if (g_report.error_events != 0 || bh_port_pdm_faulted() || g_vendor_rx == nullptr) {
    // Stopped or failed: do not enter the vendor callback, which would re-arm
    // DMA. Still count the interrupt for the shutdown observation.
    bh_port_pdm_note_suppressed_irq();
    if (g_report.suppressed_rx != 0xFFFFFFFFu) ++g_report.suppressed_rx;
    return;
  }
  g_vendor_rx(status);
}

// Interrupt context, from pdm_rx0_err_ISR, which has already disabled the DMA
// channel and the PDM block. Record only: no teardown, no reopen, no print.
void ErrorGuard(uint32_t) {
  if (g_report.error_events != 0xFFFFFFFFu) ++g_report.error_events;
  bh_port_on_pdm_reinit();  // fails an attached capture permanently
}

}  // namespace

const char* PdmStatusName(PdmStatus status) {
  switch (status) {
    case kPdmNeverInitialized: return "NEVER_INITIALIZED";
    case kPdmReady: return "READY";
    case kPdmTableMismatch: return "TABLE_MISMATCH";
    case kPdmReadyTimeout: return "READY_TIMEOUT";
    case kPdmInitFailed: return "INIT_FAILED";
    case kPdmGuardMissing: return "GUARD_MISSING";
    case kPdmErrorInterrupt: return "ERROR_INTERRUPT";
  }
  return "UNKNOWN";
}

PdmStatus PdmInitOnce() {
  if (g_report.status != kPdmNeverInitialized) return g_report.status;
  if (!TableMatches() || pdm_rx_handles[0] != nullptr) {
    g_report.status = kPdmTableMismatch;
    return g_report.status;
  }
  hx_lib_audio_set_if(AUDIO_IF_PDM);
  g_report.audio_rc = static_cast<int>(hx_lib_audio_init());

  const BfPdmRxDev& d = pdm_rx_devs[0];
  PdmStatus status = kPdmReady;
  if (g_report.ready_timeout != 0) {
    status = kPdmReadyTimeout;
  } else if (g_report.audio_rc != AUDIO_NO_ERROR) {
    status = kPdmInitFailed;
  } else if (g_report.open_calls != 1 || g_report.register_calls != 1 || pdm_rx_handles[0] != &d ||
             d.rx_cb != RxGuard || d.err_cb != ErrorGuard) {
    status = kPdmGuardMissing;
  } else if (g_report.error_events != 0) {
    status = kPdmErrorInterrupt;
  }
  // Anything but a fully guarded driver is closed with the vendor teardown.
  if (status != kPdmReady && pdm_rx_handles[0] != nullptr) io_pdm_rx_close(0);
  g_report.status = status;
  return status;
}

bool PdmUsable() { return g_report.status == kPdmReady && g_report.error_events == 0; }

const PdmReport& PdmGetReport() { return g_report; }

#if defined(BIRDHOUSE_HOST_BUILD)
void PdmTestReset() {
  g_report.status = kPdmNeverInitialized;
  g_report.audio_rc = 0;
  g_report.open_calls = g_report.register_calls = 0;
  g_report.ready_polls = g_report.ready_ticks = g_report.ready_word = g_report.ready_timeout = 0;
  g_report.error_events = g_report.suppressed_rx = 0;
  g_vendor_rx = nullptr;
}
#endif

}  // namespace bf

// Replacement for the vendor io_pdm_rx_open(), reached through --wrap from
// hx_drv_pdm_init(). It performs the vendor function's stores, interrupt
// installation and PDM_EN write in the same order for the DMA configuration of
// this board, and differs in one thing: the ready wait has limits. The vendor
// function is not linked into the image.
extern "C" uint32_t __wrap_io_pdm_rx_open(uint32_t dev_id) {
  using bf::g_report;
  ++g_report.open_calls;
  // Unreachable mismatch cases: PdmInitOnce() verified both before the HAL was
  // entered. A nonzero return is the vendor function's own refusal value.
  if (dev_id != 0 || !bf::TableMatches() || pdm_rx_handles[0] != nullptr) return 1;

  BfPdmRxDev* const dev = &pdm_rx_devs[0];
  uint32_t* const desc = pdm_rx_dma_descriptors;
  dev->channel_count = dev->channels;
  dev->done = 0;
  pdm_rx_handles[0] = dev;
  dev->started = 0;
  dev->position = 0;
  dev->queued = 0;
  dev->descriptors = desc;
  // Two linked uDMA descriptors reading the PDM receive FIFO register.
  desc[4] = 0;
  desc[0] = 0;
  desc[5] = dev->base + bf::kRxDmaRegisterOffset;
  desc[1] = dev->base + bf::kRxDmaRegisterOffset;
  desc[6] = 0;
  desc[2] = 0;
  desc[3] = BF_ADDR32(desc + 4);
  desc[7] = BF_ADDR32(desc);
  int_handler_install(dev->dma + bf::kDmaDoneVectorBase, dev->rx_isr);
  int_handler_install(dev->dma + bf::kDmaErrorVectorBase, dev->err_isr);
  int_handler_install(dev->irq_err, dev->err_isr);
  int_handler_install(dev->irq_clip, dev->clip_isr);
  int_enable(dev->irq_err);
  _arc_aux_write(dev->base, 1);

  const uint32_t start = BF_TICKS();
  for (uint32_t poll = 1; poll <= bf::kPdmReadyPollLimit; ++poll) {
    const uint32_t word = _arc_aux_read(dev->base);
    const uint32_t ticks = BF_TICKS() - start;
    g_report.ready_polls = poll;
    g_report.ready_ticks = ticks;
    g_report.ready_word = word;
    if ((word & bf::kReadyBit) != 0) return 0;
    if (ticks >= bf::kPdmReadyTickLimit) break;
  }
  g_report.ready_timeout = 1;
  return 1;  // hx_drv_pdm_init() now calls io_pdm_rx_close() and fails
}

// hx_lib_audio_init() registers its receive and error callbacks through this
// vendor HAL function; the substitution below is the only registration in the
// image.
extern "C" PDM_ERROR_E __wrap_hx_drv_pdm_register_cb(PDM_DEV_INFO* info) {
  if (info == nullptr || info->pdm_rx_cb == nullptr) return PDM_ERROR_INVALID_PARAMETERS;
  PDM_DEV_INFO guarded = *info;
  bf::g_vendor_rx = info->pdm_rx_cb;
  guarded.pdm_rx_cb = bf::RxGuard;
  guarded.pdm_err_cb = bf::ErrorGuard;
  ++bf::g_report.register_calls;
  return __real_hx_drv_pdm_register_cb(&guarded);
}
