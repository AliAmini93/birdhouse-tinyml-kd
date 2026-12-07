// Entry point and platform services of the boot-first Birdhouse application.
//
// This replaces the vendor scenario application. Between reset and the first
// identity reply the application does not construct the vendor EI device object
// and does not touch camera, accelerometer, flash XIP, debugger, WebUSB, the
// vendor AT server, the audio library, the PDM block or the model arena. The
// vendor board_init() still runs its own driver initialisations before main(),
// including hx_lib_i2ccomm_open() for the I2C-slave link: the same calls as in
// the Boot Probe. Order:
//
//   vendor reset code and board_init(), as in the Boot Probe observed on
//   hardware; unlike that probe, xprintf_setup() is wrapped to nothing and
//   UART1 is opened and driven here (bf_uart_hw.c says what is unproven)
//   -> main(): LED, TIMER_1, boot signature on the red LED
//   -> UART1 configuration check; on failure blink forever, no serial, no PDM
//   -> console loop
#if !defined(BIRDHOUSE_HOST_BUILD)

#include <cstdarg>
#include <cstdint>

#include "firmware/himax_arc/birdhouse/bh_pdm_diag.h"
#include "firmware/himax_arc/birdhouse/bh_port.h"
#include "firmware/himax_arc/birdhouse/bh_runtime.h"
#include "firmware/himax_arc/boot_first/bf_console.h"
#include "firmware/himax_arc/boot_first/bf_transport.h"
#include "firmware/himax_arc/boot_first/bf_uart_hw.h"

extern "C" {
#include "arc/arc.h"
#include "arc/arc_builtin.h"
#include "arc/arc_exception.h"
#include "io_config.h"
uint64_t board_get_cur_us(void);
// Linker script symbols: the stack occupies [_e_heap, _e_stack]; the startup
// code sets sp = _e_stack and the heap ends at _e_heap.
extern char _e_heap[];
extern char _e_stack[];
extern char _f_heap[];
void __real__dma_chan_enable(unsigned int mask, int enable);
void __wrap__dma_chan_enable(unsigned int mask, int enable);
}

static_assert(IO_PDM_RX0_DMA == kBhPdmDmaChannel, "PDM DMA mapping changed; re-audit diagnostics");
extern "C" void __wrap__dma_chan_enable(unsigned int mask, int enable) {
  bh_port_pdm_diag_enable_event(mask, enable);
  __real__dma_chan_enable(mask, enable);
}

BhPdmDmaStatus bh_port_pdm_diag_read_status() {
  // SDK arc_udma.c read-only getters and _dmac_wait_channel define these bits.
  // Reads never use a clear/ack API or the banked IRQ_SELECT interface.
  const uint32_t busy = _arc_aux_read(AUX_DMACSTAT0);
  const uint32_t complete = _arc_aux_read(AUX_DMACSTAT1);
  const uint32_t irq = _arc_aux_read(AUX_DMACIRQ);
  const BhPdmDmaStatus s = {kBhPdmDiagValid, (busy >> kBhPdmDmaChannel) & 1u,
      (complete >> kBhPdmDmaChannel) & 1u,
      (complete >> (kBhPdmDmaChannel + 16)) & 1u, (irq >> kBhPdmDmaChannel) & 1u};
  return s;
}
uint32_t bh_port_pdm_diag_read_word(const uint32_t* word) {
  // Only called with an aligned address inside our lifetime-static DMA buffer.
  return _arc_read_uncached_32(const_cast<uint32_t*>(word));
}

uint64_t bh_port_now_us() { return board_get_cur_us(); }
bool bh_port_vendor_busy() { return false; }  // no vendor application is linked
uint32_t bh_port_irq_save() {
  const uint32_t state = cpu_lock_save();
  __asm__ volatile("" ::: "memory");
  return state;
}
void bh_port_irq_restore(uint32_t state) {
  __asm__ volatile("" ::: "memory");
  cpu_unlock_restore(state);
}

// Main context only (single transmit owner).
void bh_port_printf(const char* format, ...) {
  va_list args;
  va_start(args, format);
  bf::VPrintf(format, args);
  va_end(args);
}

namespace {

const uint32_t kStackPaint = 0xB1D5A11Cu;
bool g_stack_painted = false;

void PaintStackOnce() {
  if (g_stack_painted) return;
  const uintptr_t low = reinterpret_cast<uintptr_t>(_e_heap);
  const uintptr_t high = reinterpret_cast<uintptr_t>(_e_stack);
  const uintptr_t sp = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
  if (high <= low || sp <= low + 512 || sp > high) return;
  for (uint32_t* p = reinterpret_cast<uint32_t*>(low);
       reinterpret_cast<uintptr_t>(p) + 256 < sp; ++p) {
    *p = kStackPaint;
  }
  g_stack_painted = true;
}

uint32_t StackPeakBytes() {
  if (!g_stack_painted) return 0;
  const uintptr_t low = reinterpret_cast<uintptr_t>(_e_heap);
  const uintptr_t high = reinterpret_cast<uintptr_t>(_e_stack);
  const uint32_t* p = reinterpret_cast<const uint32_t*>(low);
  while (reinterpret_cast<uintptr_t>(p) < high && *p == kStackPaint) ++p;
  return static_cast<uint32_t>(high - reinterpret_cast<uintptr_t>(p));
}

void Blink(unsigned on_ms, unsigned off_ms) {
  bf_red(true);
  bf_wait_ms(on_ms);
  bf_red(false);
  bf_wait_ms(off_ms);
}

}  // namespace

void bh_port_print_platform_info() {
  const unsigned long stack_size = static_cast<unsigned long>(
      reinterpret_cast<uintptr_t>(_e_stack) - reinterpret_cast<uintptr_t>(_e_heap));
  const unsigned long heap_size = static_cast<unsigned long>(
      reinterpret_cast<uintptr_t>(_e_heap) - reinterpret_cast<uintptr_t>(_f_heap));
  bh_port_printf("BIRDHOUSE INFO platform=himax-boot-first stack_size=%lu stack_painted=%d stack_peak=%lu heap_size=%lu\n",
                 stack_size, g_stack_painted ? 1 : 0, static_cast<unsigned long>(StackPeakBytes()),
                 heap_size);
}

int main() {
  bf_board_start();
  // Boot signature, before any serial access: three short blinks and one long.
  for (unsigned i = 0; i < 3; ++i) Blink(150, 150);
  Blink(900, 600);
  PaintStackOnce();

  if (!bf_uart_start()) {
    // Fail closed: two blinks per second, no serial port, no commands, no PDM.
    for (;;) {
      Blink(100, 150);
      Blink(100, 650);
    }
  }

  bool led = false;
  for (;;) {
    bf::ConsolePoll();
    bh::RuntimePoll();
    const uint64_t now = bh_port_now_us();
    bf::ConsoleMarker(now);
    const bool on = bf::LedOn(bf::ConsoleOptical(), static_cast<uint32_t>(now / 1000));
    if (on != led) {
      led = on;
      bf_red(on);
    }
  }
}

#endif  // !BIRDHOUSE_HOST_BUILD
