// Call counters and scratch-bank bounds of the host stand-in for the ARC MLI
// library (mock_mli.cc).
#ifndef BIRDHOUSE_HIMAX_TESTS_MOCK_MLI_H_
#define BIRDHOUSE_HIMAX_TESTS_MOCK_MLI_H_

#include <cstdint>

namespace mock_mli {

struct Counters {
  uint32_t conv2d;
  uint32_t depthwise;
  uint32_t fully_connected;
  uint32_t moves;
  uint32_t subtensors;
  uint64_t moved_bytes;
  // Accesses that would have left a registered scratch bank. They are not
  // carried out; the first one is described.
  uint32_t bank_overruns;
  uint32_t first_overrun_request;    // bytes the access covers
  uint32_t first_overrun_room;       // bytes left in the bank at that address
  uint32_t first_overrun_conv2d;     // kernel calls completed before it
  uint32_t first_overrun_depthwise;
};

const Counters& counters();
void ResetCounters();

// Registers the two XY scratch banks of the vendor kernels (host addresses).
// On the board each bank is a 32 KiB closely coupled memory; an access past its
// end is an access outside that memory. The stand-in refuses such accesses and
// counts them instead of touching neighbouring host memory.
void SetScratchBanks(const void* bank_a, uint32_t size_a, const void* bank_b, uint32_t size_b);

}  // namespace mock_mli

#endif  // BIRDHOUSE_HIMAX_TESTS_MOCK_MLI_H_
