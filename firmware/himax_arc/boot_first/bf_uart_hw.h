// Board access of the boot-first application (C linkage).
#ifndef BIRDHOUSE_HIMAX_BF_UART_HW_H_
#define BIRDHOUSE_HIMAX_BF_UART_HW_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void bf_board_start(void);        // red LED off, TIMER_1 free running
void bf_wait_ms(unsigned ms);     // bounded even if the timer is not running
void bf_red(bool on);
// UART1 921600 8N1, sidebands idle. False: nothing may use the serial port.
bool bf_uart_start(void);

#ifdef __cplusplus
}
#endif

#endif  // BIRDHOUSE_HIMAX_BF_UART_HW_H_
