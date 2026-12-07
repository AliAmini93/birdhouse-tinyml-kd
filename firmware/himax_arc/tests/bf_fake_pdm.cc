#include "firmware/himax_arc/tests/bf_fake_pdm.h"

#include <cstdio>
#include <cstring>

extern "C" {
uint32_t __wrap_io_pdm_rx_open(uint32_t dev_id);
PDM_ERROR_E __wrap_hx_drv_pdm_register_cb(PDM_DEV_INFO* info);
PDM_ERROR_E __real_hx_drv_pdm_register_cb(PDM_DEV_INFO* info);
BfPdmRxDev pdm_rx_devs[2];
BfPdmRxDev* pdm_rx_handles[4];
uint32_t pdm_rx_dma_descriptors[32];
void pdm_rx0_rx_ISR(void*) {}
void pdm_rx0_err_ISR(void*) {}
void pdm_rx0_clip_ISR(void*) {}
}

namespace {

fake_pdm::Options g_options;
fake_pdm::Counters g_counters;
std::vector<std::string> g_trace;
uint32_t g_ticks = 0;
uint32_t g_enable = 0;

void Note(const char* format, uint32_t a, uint32_t b = 0) {
  char text[80];
  std::snprintf(text, sizeof(text), format, a, b);
  g_trace.push_back(text);
}

const char* HandlerName(void (*handler)(void*)) {
  if (handler == pdm_rx0_rx_ISR) return "rx";
  if (handler == pdm_rx0_err_ISR) return "err";
  if (handler == pdm_rx0_clip_ISR) return "clip";
  return handler == nullptr ? "null" : "other";
}

// The vendor receive callback re-arms and then delivers: that is what one
// completed block does in the fake audio library.
void VendorRx(uint32_t) {
  ++g_counters.vendor_rx;
  fake_aud::CompleteBlock();
}
void VendorErr(uint32_t) { ++g_counters.vendor_err; }

}  // namespace

uint32_t _arc_aux_read(uint32_t address) {
  if (address != AR_IO_PDM_RX0_PDM_EN) {
    Note("read-unexpected %x", address);
    return 0;
  }
  ++g_counters.ready_reads;
  if (g_options.error_irq_during_open && g_counters.ready_reads == 1) fake_pdm::ErrorInterrupt();
  const bool ready = g_enable == 1 && g_options.ready_on_read != fake_pdm::kNever &&
                     g_counters.ready_reads >= g_options.ready_on_read;
  return g_enable | (ready ? 2u : 0u);
}

void _arc_aux_write(uint32_t address, uint32_t value) {
  Note("write %x %u", address, value);
  if (address == AR_IO_PDM_RX0_PDM_EN) {
    g_enable = value;
    ++g_counters.enable_writes;
  }
}

int int_handler_install(uint32_t vector, void (*handler)(void*)) {
  char text[80];
  std::snprintf(text, sizeof(text), "install %u %s", vector, HandlerName(handler));
  g_trace.push_back(text);
  return 0;
}

int int_enable(uint32_t vector) {
  Note("enable %u", vector);
  return 0;
}

uint32_t fake_pdm_ticks() {
  g_ticks += g_options.tick_step;
  return g_ticks;
}

extern "C" void io_pdm_rx_close(uint32_t) {
  ++g_counters.closes;
  g_trace.push_back("close");
  BfPdmRxDev* dev = pdm_rx_handles[0];
  if (dev != nullptr) {
    dev->rx_cb = nullptr;
    dev->err_cb = nullptr;
  }
  pdm_rx_handles[0] = nullptr;
  g_enable = 0;
}

extern "C" PDM_ERROR_E __real_hx_drv_pdm_register_cb(PDM_DEV_INFO* info) {
  BfPdmRxDev* dev = pdm_rx_handles[0];
  if (dev == nullptr) return PDM_ERROR_INVALID_PARAMETERS;
  dev->rx_cb = info->pdm_rx_cb;
  dev->err_cb = info->pdm_err_cb;
  return PDM_NO_ERROR;
}

extern "C" void hx_lib_audio_set_if(uint32_t) { g_trace.push_back("set_if"); }

extern "C" AUDIO_ERROR_E hx_lib_audio_init(void) {
  ++g_counters.audio_inits;
  if (__wrap_io_pdm_rx_open(0) != 0) {  // hx_drv_pdm_init
    io_pdm_rx_close(0);
    return AUDIO_ERROR_DRIVER;
  }
  if (g_options.fail_after_open) return AUDIO_ERROR_DRIVER;
  PDM_DEV_INFO info = PDM_DEV_INFO();
  info.pdm_rx_cb = VendorRx;
  info.pdm_err_cb = VendorErr;
  if (g_options.bypass_register_wrapper) {
    __real_hx_drv_pdm_register_cb(&info);
  } else {
    __wrap_hx_drv_pdm_register_cb(&info);
  }
  if (g_options.error_irq_after_register) fake_pdm::ErrorInterrupt();
  return AUDIO_NO_ERROR;
}

namespace fake_pdm {

void Reset() {
  g_options = Options{3, 100, false, false, false, false};
  g_counters = Counters();
  g_trace.clear();
  g_ticks = 0xFFFFFF00u;  // elapsed time must survive counter wrap
  g_enable = 0;
  std::memset(pdm_rx_devs, 0, sizeof(pdm_rx_devs));
  std::memset(pdm_rx_handles, 0, sizeof(pdm_rx_handles));
  std::memset(pdm_rx_dma_descriptors, 0xEE, sizeof(pdm_rx_dma_descriptors));
  BfPdmRxDev& d = pdm_rx_devs[0];
  d.base = AR_IO_PDM_RX0_PDM_EN;
  d.id = 0;
  d.channels = IO_PDM_RX0_CH;
  d.fs = 8;
  d.dma = IO_PDM_RX0_DMA;
  d.position = d.started = d.queued = d.done = 0xEEEEEEEEu;
  d.irq_rx = IO_PDM_RX0_INT_RX_AVAIL;
  d.irq_err = IO_PDM_RX0_INT_ERR;
  d.irq_clip = IO_PDM_RX0_INT_CLP;
  d.rx_isr = pdm_rx0_rx_ISR;
  d.err_isr = pdm_rx0_err_ISR;
  d.clip_isr = pdm_rx0_clip_ISR;
  pdm_rx_devs[1].id = 4;
}

Options& options() { return g_options; }
const Counters& counters() { return g_counters; }
const std::vector<std::string>& trace() { return g_trace; }

void DmaInterrupt() {
  BfPdmRxDev* dev = pdm_rx_handles[0];
  if (dev != nullptr && dev->rx_cb != nullptr) dev->rx_cb(0);
}

void ErrorInterrupt() {
  g_enable = 0;  // pdm_rx0_err_ISR disables DMA and the block before the callback
  BfPdmRxDev* dev = pdm_rx_handles[0];
  if (dev != nullptr && dev->err_cb != nullptr) dev->err_cb(0);
}

}  // namespace fake_pdm
