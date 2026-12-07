// UART1, red LED and TIMER_1 access of the boot-first application.
//
// configure_uart, bh_tx_empty, bh_try_put and bh_try_get are textually
// identical to uart_probe/board.c (the offline tests compare them). That probe
// was never deployed: this polled transmit, the receive path and the selector
// check have NOT been observed on hardware. What was observed (2026-12-07, with
// the Boot Probe) is UART1 opened by the vendor driver at 921600 and sent with
// the vendor's interrupt transmit, through the bridge to the host.
#include "bf_uart_hw.h"
#include "embARC.h"
#include "apexextensions.h"
#include "hx_drv_iomux.h"
#include "hx_drv_uart.h"
#include "uart.h"

_Static_assert(BOARD_CONSOLE_UART_ID == USE_SS_UART_1 && BOARD_CONSOLE_UART_BAUD == 921600,
               "requires the socket/24 Grove console");
_Static_assert(BOARD_CPU_CLOCK == 400000000, "verify timing/divisor for a different build");

// The stock console opens UART and waits indefinitely on TEMT before main.
// This application owns UART1 from its first open. No console ISR transfer.
void __wrap_xprintf_setup(void) {}

static bool timer_running;

void bf_wait_ms(unsigned ms)
{
    const unsigned ticks = BOARD_CPU_CLOCK / 1000;
    for (unsigned i = 0; i < ms; ++i) {
        uint32_t start = timer_running ? _arc_aux_read(AUX_TIMER1_CNT) : 0;
        for (unsigned poll = 0; poll < ticks; ++poll) {
            if (timer_running && (uint32_t)(_arc_aux_read(AUX_TIMER1_CNT) - start) >= ticks)
                break;
            _arc_nop();
        }
    }
}

void bf_red(bool on)
{
    hx_drv_iomux_set_outvalue(IOMUX_PGPIO4, on ? IO_OUT_LOW : IO_OUT_HIGH);
}

static bool configure_uart(void)
{
    // Observe the native-pad selectors described by hx_drv_iomux.c:710-752.
    // Preserve JTAG, SPI, flash and strap routing on an unexpected board.
    uint32_t shared = _arc_read_uncached_32((void *)0xb0000044);
    uint32_t pgpio = _arc_read_uncached_32((void *)0xb0000034);
    if ((shared & ((1u << 8) | (1u << 11))) || (pgpio & (1u << 30))) return false;
    if (hx_drv_iomux_set_pmux(IOMUX_PGPIO1, IOMUX_DIR_INPUT) != IOMUX_NO_ERROR ||
        hx_drv_iomux_set_pmux(IOMUX_PGPIO8, IOMUX_DIR_OUTPUT) != IOMUX_NO_ERROR ||
        hx_drv_iomux_set_outvalue(IOMUX_PGPIO8, IO_OUT_LOW) != IOMUX_NO_ERROR) return false;

    DEV_UART *uart = hx_drv_uart_get_dev(USE_SS_UART_1);
    if (!uart || uart->uart_info.opn_cnt || uart->uart_open(BOARD_CONSOLE_UART_BAUD) != 0)
        return false;
    // LCR 3 is 8N1 with DLAB clear. io_uart_open clears IER. Check before
    // using the shared THR/RBR/DLL address or reading the divisor via ioctl.
    if (_arc_aux_read(AR_IO_UART1_LCR) != 3 || _arc_aux_read(AR_IO_UART1_IER_DLH) != 0)
        return false;
    uint32_t divisor = 0;
    io_uart_ioctl(USE_SS_UART_1, IO_UART_GET_DLx, &divisor);
    return divisor == 27 && _arc_aux_read(AR_IO_UART1_LCR) == 3;
}

bool bh_tx_empty(void)
{
    return (_arc_aux_read(AR_IO_UART1_LSR) & (1u << 6)) != 0;
}

int bh_try_put(uint8_t byte)
{
    if (_arc_aux_read(AR_IO_UART1_LCR) != 3 || _arc_aux_read(AR_IO_UART1_IER_DLH) != 0)
        return -1;
    if (!bh_tx_empty()) return 0;
    _arc_aux_write(AR_IO_UART1_RBR_THR_DLL, byte);
    return 1;
}

int bh_try_get(uint8_t *byte)
{
    uint32_t status = _arc_aux_read(AR_IO_UART1_LSR);
    if (!(status & 1u)) return 0;
    *byte = (uint8_t)_arc_aux_read(AR_IO_UART1_RBR_THR_DLL);
    return status & 0x1eu ? -1 : 1; // overrun, parity, framing, break
}

void bf_board_start(void)
{
    hx_drv_iomux_set_outvalue(IOMUX_PGPIO4, IO_OUT_HIGH);
    hx_drv_iomux_set_pmux(IOMUX_PGPIO4, IOMUX_DIR_OUTPUT);
    timer_running = timer_start(TIMER_1, TIMER_CTRL_NH, UINT32_MAX) == 0;
}

bool bf_uart_start(void)
{
    if (!configure_uart()) return false;
    // Discard anything received before the application owned the port.
    for (unsigned i = 0; i < 64; ++i) {
        uint8_t byte = 0;
        if (bh_try_get(&byte) == 0) break;
    }
    return true;
}
