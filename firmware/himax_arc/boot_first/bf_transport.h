// Bounded polled console of the boot-first application.
//
// One transmit owner: the main loop. No UART interrupt, no vendor console, no
// allocation, no interrupt masking. Every wait has a poll limit. Received bytes
// are moved into a software ring both from the main loop and from inside the
// transmit wait, so a command that arrives while a line is being sent is kept.
//
// Vendor xprintf() calls elsewhere in the image (including two in interrupt
// context inside the prebuilt audio library) write nothing: xprintf_setup() is
// wrapped to a no-op, so no vendor output device is ever installed.
#ifndef BIRDHOUSE_HIMAX_BF_TRANSPORT_H_
#define BIRDHOUSE_HIMAX_BF_TRANSPORT_H_

#include <cstdarg>
#include <cstddef>
#include <cstdint>

extern "C" {
// Board operations, same contract as uart_probe/board.c (offline tested only;
// see bf_uart_hw.c): put returns 1 for a THR store, 0 for busy, negative for
// failure; get returns 1, 0 for no data, or negative for a received byte with a
// line error.
int bh_try_put(uint8_t byte);
int bh_try_get(uint8_t* byte);
}

namespace bf {

constexpr uint32_t kTxPollsPerByte = 65536;
constexpr uint32_t kRxRing = 128;
constexpr uint32_t kRxPerPump = 32;
constexpr size_t kTxLineBytes = 384;

// Moves at most kRxPerPump bytes from the UART into the ring.
void RxPump();
// Oldest received byte. *bad is set for a line error or if bytes were lost
// after this one. Returns false if the ring is empty.
bool RxPop(uint8_t* byte, bool* bad);

// Sends the bytes, expanding '\n' to CR LF. After one transmit failure the
// transmitter stays off for the rest of this boot and this returns false.
bool TxWrite(const char* data, size_t length);
// Formats at most kTxLineBytes-1 characters; a longer line is cut, terminated
// and counted.
void VPrintf(const char* format, va_list args);
bool TxFaulted();
uint32_t TxTruncatedLines();
uint32_t RxLost();

#if defined(BIRDHOUSE_HOST_BUILD)
void TransportTestReset();
#endif

}  // namespace bf

#endif  // BIRDHOUSE_HIMAX_BF_TRANSPORT_H_
