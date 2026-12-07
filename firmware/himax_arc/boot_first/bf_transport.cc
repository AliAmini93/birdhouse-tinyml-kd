#include "firmware/himax_arc/boot_first/bf_transport.h"

#include <cstdio>

namespace bf {
namespace {

const uint16_t kBadByte = 0x100;

uint16_t g_ring[kRxRing];
uint32_t g_head = 0;  // next free
uint32_t g_tail = 0;  // oldest
uint32_t g_lost = 0;
bool g_gap = false;  // bytes were dropped since the last stored one
bool g_tx_fault = false;
uint32_t g_truncated = 0;

void Push(uint8_t byte, bool bad) {
  const uint32_t next = (g_head + 1) % kRxRing;
  if (next == g_tail) {
    // Full. Mark the bytes on both sides of the gap, so that neither a cut line
    // nor the remains of a following one can be accepted as a command.
    g_ring[(g_head + kRxRing - 1) % kRxRing] |= kBadByte;
    g_gap = true;
    if (g_lost != 0xFFFFFFFFu) ++g_lost;
    return;
  }
  g_ring[g_head] = static_cast<uint16_t>(byte | (bad || g_gap ? kBadByte : 0));
  g_gap = false;
  g_head = next;
}

bool TxByte(uint8_t byte) {
  for (uint32_t i = 0; i < kTxPollsPerByte; ++i) {
    const int n = bh_try_put(byte);
    if (n == 1) return true;
    if (n < 0) break;
    RxPump();
  }
  g_tx_fault = true;
  return false;
}

}  // namespace

void RxPump() {
  for (uint32_t i = 0; i < kRxPerPump; ++i) {
    uint8_t byte = 0;
    const int n = bh_try_get(&byte);
    if (n == 0) return;
    Push(byte, n < 0);
  }
}

bool RxPop(uint8_t* byte, bool* bad) {
  if (g_tail == g_head) return false;
  const uint16_t entry = g_ring[g_tail];
  g_tail = (g_tail + 1) % kRxRing;
  *byte = static_cast<uint8_t>(entry);
  *bad = (entry & kBadByte) != 0;
  return true;
}

bool TxWrite(const char* data, size_t length) {
  if (g_tx_fault) return false;
  for (size_t i = 0; i < length; ++i) {
    if (data[i] == '\n' && !TxByte('\r')) return false;
    if (!TxByte(static_cast<uint8_t>(data[i]))) return false;
  }
  return true;
}

void VPrintf(const char* format, va_list args) {
  char line[kTxLineBytes];
  const int n = vsnprintf(line, sizeof(line), format, args);
  if (n < 0) return;
  size_t length = static_cast<size_t>(n);
  const bool cut = length >= sizeof(line);
  if (cut) length = sizeof(line) - 1;
  TxWrite(line, length);
  if (cut) {
    if (g_truncated != 0xFFFFFFFFu) ++g_truncated;
    TxWrite("\n", 1);
  }
}

bool TxFaulted() { return g_tx_fault; }
uint32_t TxTruncatedLines() { return g_truncated; }
uint32_t RxLost() { return g_lost; }

#if defined(BIRDHOUSE_HOST_BUILD)
void TransportTestReset() {
  g_head = g_tail = g_lost = g_truncated = 0;
  g_gap = g_tx_fault = false;
}
#endif

}  // namespace bf
