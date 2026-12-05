#include "transport.h"

static char beacon[] __attribute__((section(".sdata"))) = "BH-UART-261205\r\n";
static const char identity[] = "BH-ID-261205\r\n";
static const char request[] = "ID?";

// Match a complete CR-terminated line, even when it spans cycles. Discard a
// malformed/overlong line until CR. The state never indexes past the token.
static bool identity_requested(void)
{
    static unsigned matched;
    bool reply = false;
    for (unsigned i = 0; i < BH_RX_LIMIT; ++i) {
        uint8_t byte = 0;
        int n = bh_try_get(&byte);
        if (n == 0) break;
        if (n < 0) {
            matched = sizeof(request);
        } else if (byte == '\r') {
            reply |= matched == sizeof(request) - 1;
            matched = 0;
        } else if (matched < sizeof(request) - 1 && byte == (uint8_t)request[matched]) {
            ++matched;
        } else {
            matched = sizeof(request);
        }
    }
    return reply;
}

enum bh_signal bh_cycle(bool configured)
{
    if (!configured) return BH_CONFIG;
    bool reply = identity_requested();
    const char *data = reply ? identity : beacon;
    unsigned length = reply ? sizeof(identity) - 1 : sizeof(beacon) - 1;
    unsigned sent = 0;
    for (unsigned i = 0; i < BH_TX_POLLS && sent < length; ++i) {
        int n = bh_try_put((uint8_t)data[sent]);
        if (n == 1) ++sent;
        else if (n != 0) return BH_WRITE;
    }
    if (sent < length) return BH_WRITE;
    for (unsigned i = 0; i < BH_TX_POLLS; ++i) {
        if (bh_tx_empty()) return reply ? BH_ID_DRAINED : BH_DRAINED;
    }
    return BH_SUBMITTED;
}

void bh_entry_mark(void)
{
    bh_red(true);
    bh_wait_ms(650);
    bh_red(false);
    bh_wait_ms(450);
}

void bh_display(enum bh_signal signal)
{
    for (unsigned i = 0; i < (unsigned)signal; ++i) {
        bh_red(true);
        bh_wait_ms(120);
        bh_red(false);
        bh_wait_ms(180);
    }
    bh_wait_ms(950);
}
