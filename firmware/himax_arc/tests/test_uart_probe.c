#include "../uart_probe/transport.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const char *input = "";
static int bad_rx = -1;
static unsigned received, reads, put_calls, stores, drain_reads;
static unsigned busy_polls, capacity = 40, empty_after;
static int failed_at = -1;
static char output[40];
static bool red;
static unsigned delay_count, delays[16];
static bool states[16];

int bh_try_get(uint8_t *byte)
{
    ++reads;
    if (!input[received]) return 0;
    *byte = (uint8_t)input[received++];
    return (int)received - 1 == bad_rx ? -1 : 1;
}

int bh_try_put(uint8_t byte)
{
    ++put_calls;
    if ((int)stores == failed_at) return -1;
    if (put_calls <= busy_polls || stores >= capacity) return 0;
    assert(stores < sizeof(output) - 1);
    output[stores++] = (char)byte;
    return 1;
}

bool bh_tx_empty(void) { return ++drain_reads > empty_after; }
void bh_red(bool on) { red = on; }
void bh_wait_ms(unsigned ms)
{
    assert(delay_count < 16);
    states[delay_count] = red;
    delays[delay_count++] = ms;
}

static void reset_tx(void)
{
    stores = put_calls = drain_reads = 0;
    memset(output, 0, sizeof(output));
}

static void expect_frame(bool id)
{
    assert(bh_cycle(true) == (id ? BH_ID_DRAINED : BH_DRAINED));
    assert(strcmp(output, id ? "BH-ID-261205\r\n" : "BH-UART-261205\r\n") == 0);
}

static void check_display(enum bh_signal code)
{
    delay_count = 0;
    bh_display(code);
    assert(delay_count == 2u * code + 1);
    for (unsigned i = 0; i < (unsigned)code; ++i) {
        assert(states[2*i] && delays[2*i] == 120);
        assert(!states[2*i+1] && delays[2*i+1] == 180);
    }
    assert(!states[delay_count-1] && delays[delay_count-1] == 950);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *test = argv[1];
    if (!strcmp(test, "optical")) {
        bh_entry_mark();
        assert(delay_count == 2 && states[0] && delays[0] == 650);
        assert(!states[1] && delays[1] == 450);
        for (int i = BH_CONFIG; i <= BH_ID_DRAINED; ++i) check_display(i);
    } else if (!strcmp(test, "configuration")) {
        assert(bh_cycle(false) == BH_CONFIG && !reads && !put_calls && !drain_reads);
    } else if (!strcmp(test, "late_ready")) {
        busy_polls = BH_TX_POLLS - 16;
        empty_after = BH_TX_POLLS - 1;
        expect_frame(false);
        assert(put_calls == BH_TX_POLLS && drain_reads == BH_TX_POLLS);
    } else if (!strcmp(test, "busy")) {
        capacity = 0;
        assert(bh_cycle(true) == BH_WRITE && put_calls == BH_TX_POLLS && !stores && !drain_reads);
    } else if (!strcmp(test, "partial")) {
        capacity = 4;
        assert(bh_cycle(true) == BH_WRITE && put_calls == BH_TX_POLLS && !drain_reads);
        assert(!strcmp(output, "BH-U"));
        capacity = 40;
        reset_tx();
        expect_frame(false);
    } else if (!strcmp(test, "store_error")) {
        failed_at = 2;
        assert(bh_cycle(true) == BH_WRITE && stores == 2 && put_calls == 3 && !drain_reads);
    } else if (!strcmp(test, "drain_timeout")) {
        empty_after = BH_TX_POLLS;
        assert(bh_cycle(true) == BH_SUBMITTED && drain_reads == BH_TX_POLLS);
        assert(!strcmp(output, "BH-UART-261205\r\n"));
    } else if (!strcmp(test, "split_id")) {
        input = "ID";
        expect_frame(false);
        input = "ID?\r";
        reset_tx();
        expect_frame(true);
    } else if (!strcmp(test, "rx_limit")) {
        input = "xxxxxxxxxxxxxxxxID?\rID?\r";
        expect_frame(false);
        assert(reads == BH_RX_LIMIT && received == BH_RX_LIMIT);
        reset_tx();
        expect_frame(true); // first suffix discarded, second line valid
    } else if (!strcmp(test, "malformed")) {
        input = "xID?\rID??\rID?\n\r";
        expect_frame(false);
    } else if (!strcmp(test, "rx_error")) {
        input = "ID?\r";
        bad_rx = 1;
        expect_frame(false);
    } else if (!strcmp(test, "coalesced_id")) {
        input = "ID?\rID?\r";
        expect_frame(true); // at most one reply per cycle
        reset_tx();
        expect_frame(false);
    } else {
        return 2;
    }
    printf("PASS %s\n", test);
    return 0;
}
