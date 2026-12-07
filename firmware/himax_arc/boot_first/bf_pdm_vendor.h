// Layout of the private data of the prebuilt PDM driver object (pdm_rx.o),
// established from the disassembly of the pinned object
// (sha256 53bda7ef6089cc9874c3556a84ab5e7c23d983f6286a2b9e8d28b7c4f360958d,
// member of library/prebuilt_lib/libembarc_72pin_gnu.a). The build refuses any
// other object, and PdmInitOnce() checks the table values at run time.
//
// The build makes the five file-local symbols below global in a private copy of
// that object (symbol table only; no code or data byte changes).
#ifndef BIRDHOUSE_HIMAX_BF_PDM_VENDOR_H_
#define BIRDHOUSE_HIMAX_BF_PDM_VENDOR_H_

#include <cstdint>

struct BfPdmRxDev {
  uint32_t base;                // 0x00 first PDM aux register (PDM_EN)
  uint8_t id;                   // 0x04
  uint8_t channels;             // 0x05
  uint8_t fs;                   // 0x06
  uint8_t dma;                  // 0x07 uDMA channel
  uint32_t channel_count;       // 0x08
  uint32_t position;            // 0x0c
  uint32_t started;             // 0x10
  uint32_t buffer[2];           // 0x14
  uint32_t length[2];           // 0x1c
  uint32_t queued;              // 0x24
  uint32_t done;                // 0x28
  uint32_t* descriptors;        // 0x2c
  void (*rx_cb)(uint32_t);      // 0x30
  void (*err_cb)(uint32_t);     // 0x34
  void (*clip_cb)(uint32_t);    // 0x38
  uint8_t irq_rx;               // 0x3c
  uint8_t irq_err;              // 0x3d
  uint8_t irq_clip;             // 0x3e
  uint8_t reserved;             // 0x3f
  void (*rx_isr)(void*);        // 0x40
  void (*err_isr)(void*);       // 0x44
  void (*clip_isr)(void*);      // 0x48
};

extern "C" {
extern BfPdmRxDev pdm_rx_devs[2];
extern BfPdmRxDev* pdm_rx_handles[4];
extern uint32_t pdm_rx_dma_descriptors[];  // 8 words per device
void pdm_rx0_rx_ISR(void*);
void pdm_rx0_err_ISR(void*);
void pdm_rx0_clip_ISR(void*);
void io_pdm_rx_close(uint32_t dev_id);  // vendor teardown, contains no wait loop
}

#endif  // BIRDHOUSE_HIMAX_BF_PDM_VENDOR_H_
