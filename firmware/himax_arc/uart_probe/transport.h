#ifndef BH_UART_PROBE_TRANSPORT_H
#define BH_UART_PROBE_TRANSPORT_H

#include <stdbool.h>
#include <stdint.h>

enum bh_signal {
    BH_CONFIG = 2,
    BH_WRITE = 3,
    BH_SUBMITTED = 4,
    BH_DRAINED = 5,
    BH_ID_DRAINED = 6
};

enum { BH_TX_POLLS = 65536, BH_RX_LIMIT = 16 };

// Board operations are synchronous. put returns 1 for a THR store, 0 for
// busy, negative for failure. get returns 1, 0 or a discarded invalid byte.
int bh_try_put(uint8_t byte);
int bh_try_get(uint8_t *byte);
bool bh_tx_empty(void);
void bh_red(bool on);
void bh_wait_ms(unsigned ms);

void bh_entry_mark(void);
enum bh_signal bh_cycle(bool configured);
void bh_display(enum bh_signal signal);

#endif
