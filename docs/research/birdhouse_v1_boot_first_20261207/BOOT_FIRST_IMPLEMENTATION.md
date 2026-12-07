# Boot-first implementation

2026-12-07. Build with `tools/himax/sdk_make.sh <new-out-dir> BH_BOOT_FIRST=1 -j8`. Sources: [`firmware/himax_arc/boot_first/`](../../../firmware/himax_arc/boot_first/).

## Shape

The vendor scenario application (Edge Impulse firmware) is **not linked**. The image is: vendor reset code, BSP and drivers; a first-party entry point, console and PDM guard; the existing Birdhouse capture, runtime and model code; the frozen preprocessing and model; and the TensorFlow Lite Micro / MLI objects of the pinned SDK. Nothing in the vendor tree is edited.

| File | Role |
|---|---|
| `bf_board.cc` | `main()`, port services, DMA status reads |
| `bf_uart_hw.c` | UART1, red LED, TIMER_1 |
| `bf_transport.{cc,h}` | bounded polled transmit and receive ring |
| `bf_console.{cc,h}` | dispatcher, identity, capture gate, LED states |
| `bf_pdm_guard.{cc,h}`, `bf_pdm_vendor.h` | [PDM containment](PDM_SAFETY_DECISION.md) |
| `boot_first.mk` | object selection and four link wraps |

Link wraps: `xprintf_setup`, `io_pdm_rx_open`, `hx_drv_pdm_register_cb`, `_dma_chan_enable`. The old build's wraps of `is_inference_running`, `hx_drv_pdm_deinit` and the vendor AT parser are gone with the vendor application.

One link hazard was found and handled: the SDK holds two different bodies of `tflite::MultiplyByQuantizedMultiplier`, and link order picks one. Linking the TFLite Micro objects from a static archive silently changed the arithmetic. They are linked as direct objects in the vendor order; the audit compares the model, preprocessing and capture code instruction by instruction with the original full build.

`bf_pdm_rx_vendor.o` is a private copy of the hash-pinned vendor `pdm_rx.o` with five local symbols made global. Section bytes and relocations are unchanged (audited).

## Start-up order

1. Boot ROM and vendor loader (same loader bytes as the factory image).
2. Reset code: all interrupts disabled (`exc_int_init`), C runtime, two static constructors (one first-party, one libstdc++).
3. `board_main` → `board_init`: the vendor's driver initialisations, **the same call list as the observed Boot Probe**. This includes timers, DMA controller, clock and pin-mux drivers, I2C, SPI and image-pipeline driver set-up, and `hx_lib_i2ccomm_open()` for the I2C-slave link. `xprintf_setup` is wrapped to nothing, so the vendor's unbounded console wait does not exist.
4. `main`: LED, TIMER_1, start signature on the red LED. No serial yet.
5. UART1 check and open. On failure: blink forever; no serial, no commands, no PDM.
6. Console loop. A boot line is repeated every 2 s until a first line is received.

Not linked at all: the vendor application with its EI device object, camera and accelerometer code, debugger, WebUSB and AT server. Vendor driver-library code stays linked: `board_init` still runs the sensor-control set-up, and installing the SPI master queries and disables flash XIP, both as in the Boot Probe. The XIP-enable entry points are linked but have no direct caller. Linked but not entered before an accepted run: audio library, PDM driver, model arena. The audit checks that constructors, bring-up, boot line and identity reach no audio or model initialisation (direct calls).

## Serial

| Item | Choice |
|---|---|
| Port | UART1, 921600 8N1, divisor 27; host must assert DTR (RTS false) |
| Selector gate | requires bits 8 and 11 of the shared selector and bit 30 of the PGPIO selector to be clear; otherwise fail closed without touching routing |
| Sideband | PGPIO1 input, PGPIO8 output low |
| Ownership | one transmitter (main loop), no UART interrupt, no vendor console |
| Bounds | 65,536 polls per byte, then transmit off until reboot; 32 bytes per receive pump into a 128-byte ring; 383 characters per line |
| Receive errors | line errors and ring overflow poison the affected bytes; a damaged line is rejected as a whole |

The transmit wait also moves received bytes into the ring, so a command arriving during a reply is not lost. Vendor `xprintf`/stdio calls elsewhere, including two inside interrupt handlers of the audio library, have no output device.

**Side effect:** vendor exception and assertion messages are therefore silent. A crash shows only as a stopped LED pattern or missing replies.

## Wire contract

Printable ASCII; a line ends with CR; LF ignored; at most 64 characters; no echo, no prompt. Replies are CR LF lines starting with `BIRDHOUSE `.

| Command | Effect |
|---|---|
| `AT+BIRDINFO?` | framed identity (`BEGIN proto=bf1` … `END proto=bf1`); reads state only |
| `AT+BIRDPDM?`, `AT+BIRDLAST?`, `AT+BIRDDMA?` | stored reports |
| `AT+BIRDDMA=1` | arm the shutdown observation; needs a served identity |
| `AT+BIRDRUN` / `=1` | the one capture; needs identity and arm |
| `AT+BIRDSTOP` | cancel |
| `AT+BIRDSELFTEST[=n]`, `AT+BIRDSYNTH=n` | model path without a microphone |
| `AT+BIRDPCM=`, `AT+BIRDFEAT=` | bounded dumps of stored data (not part of any proposed test) |

Identity counts as served only if the whole reply was transmitted.

## Build identity

`build=BHF1-<16 hex>` and `source_sha256` are generated from the contents of the firmware sources (Birdhouse, boot-first, preprocessing, model, test vectors). They do not depend on a commit hash and identify the sources, not the binary; the binary is identified by the UF2 hash.

## Optical states

See [the owner test](NEXT_OWNER_TEST.md#gate-b--watch-the-red-led-then-one-identity-session). The LED is driven from the main loop and does not touch PDM timing.

## What is not proven

- **Polled transmit** has not run on hardware. The Boot Probe used the vendor's interrupt transmit.
- **Receive** (host → Himax) has never been observed.
- **Selector register values** were never read on the board. The Boot Probe transmitting on the native pads implies bits 8 and 30 are clear; no code writing bit 11 was found.
- The transport functions are textually those of the UART probe that was **never deployed**.
- `hx_lib_i2ccomm_open()` leaves the vendor I2C slave available. An external I2C master was not considered; connect none.
- **Stack:** partial frame sums are 520 bytes (identity) and 1,660 bytes (inference) of 8,188. This excludes library, MLI and interrupt frames and is **not a bound**. The on-device `stack_peak` field is a painted-stack measurement of what has run so far.
- The audit follows direct calls; indirect transfers are reviewed on the capture path only.
