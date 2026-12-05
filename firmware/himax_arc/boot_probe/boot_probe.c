#include "embARC.h"
#include "hx_drv_iomux.h"
#include "hx_drv_timer.h"
#include "hx_drv_uart.h"
#include "uart.h"

// Grove Vision AI NORF V1.1 RGB6, common anode, red on PGPIO4.
static const IOMUX_INDEX_E red_led = IOMUX_PGPIO4;
// Keep the generator's .sdata descriptor nonempty with actual transmitted data.
static uint8_t heartbeat[] __attribute__((section(".sdata"))) = "BHBOOT-261205\r\n";
_Static_assert(sizeof(heartbeat) - 1 <= 16, "heartbeat must fit in the UART1 FIFO");

static void pulse_red(void)
{
    hx_drv_iomux_set_outvalue(red_led, IO_OUT_LOW);
    board_delay_ms(160);
    hx_drv_iomux_set_outvalue(red_led, IO_OUT_HIGH);
    board_delay_ms(160);
}

int main(void)
{
    // Board support has already installed GPIO and opened the UART1 console.
    hx_drv_iomux_set_outvalue(red_led, IO_OUT_HIGH);
    hx_drv_iomux_set_pmux(red_led, IOMUX_DIR_OUTPUT);
    DEV_UART *uart = hx_drv_uart_get_dev(USE_SS_UART_1);

    for (;;) {
        pulse_red();
        pulse_red();
        int32_t available = 0;
        uint32_t length = sizeof(heartbeat) - 1;
        // Skip a busy TX cycle. The low-level interrupt path submits one
        // FIFO-sized frame without the SDK console's wait-for-empty loop.
        if (uart && uart->uart_control(UART_CMD_GET_TXAVAIL, &available) == 0 &&
            available >= (int32_t)length) {
            io_uart_write(USE_SS_UART_1, heartbeat, &length, UART_TRANSFER_INT);
        }
        board_delay_ms(860);
    }
}
