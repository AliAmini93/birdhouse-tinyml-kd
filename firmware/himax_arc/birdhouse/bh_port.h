// Platform services the Birdhouse runtime needs. Implemented by
// bh_pdm_port.cc + bh_arc_glue.cc on the Himax, and by fakes in the host tests.
#ifndef BIRDHOUSE_HIMAX_BH_PORT_H_
#define BIRDHOUSE_HIMAX_BH_PORT_H_

#include <cstdint>

namespace bh {
class Capture;
}

// Starts PDM capture; audio blocks are delivered to `capture` from interrupt
// context until bh_port_pdm_stop(). At most one transfer attempt per process
// lifetime. Success reports the API result, not measured DMA progress.
int bh_port_pdm_start(bh::Capture* capture);
// Detaches under saved IRQ state, permanently quarantines starts, then attempts
// vendor stop. Even success does not establish DMA/IRQ quiescence. An explicit
// stop retry is permitted but cannot lift quarantine. No callback may touch the
// detached object. Production has no quarantine reset API.
int bh_port_pdm_stop();
bool bh_port_pdm_faulted();
bool bh_port_vendor_busy();  // vendor inference or camera streaming owns resources
uint32_t bh_port_pdm_late_callbacks();  // lifetime count, not per-capture stats
// Boot-first build only: its receive guard swallows a completion that arrives
// after stop or after a PDM error, and counts it in the same lifetime counter.
// Interrupt context.
void bh_port_pdm_note_suppressed_irq();
// Single-core IRQ exclusion with compiler memory barriers; restore prior state.
uint32_t bh_port_irq_save();
void bh_port_irq_restore(uint32_t state);
// Called when the PDM driver is torn down and restarted by the audio library's
// own error handling (FIFO overflow). Interrupt context.
void bh_port_on_pdm_reinit();

// Microseconds, NOT monotonic. On the Himax this may be off by one second for a
// single reading (see bh_config.h).
uint64_t bh_port_now_us();

// printf subset: %s %c %d %u %ld %lu %lx, with width and zero padding.
// No floating point, no 64-bit integers.
void bh_port_printf(const char* format, ...);

// Prints platform facts as "BIRDHOUSE INFO ..." lines (stack use on the Himax).
void bh_port_print_platform_info();

#endif  // BIRDHOUSE_HIMAX_BH_PORT_H_
