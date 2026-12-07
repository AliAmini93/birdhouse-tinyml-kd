# Birdhouse on the Himax HX6537-A (Seeed Grove Vision AI V1)

**2026-12-07 status.** The owner reported exact Boot Probe frames arriving on Windows
([milestone](../../docs/research/birdhouse_v1_uart_recovery_20261205/PHYSICAL_UART_TX_MILESTONE_20261207.md)).
A boot-first full application (`boot_first/`) is built and checked offline and awaits
owner review ([next owner test](../../docs/research/birdhouse_v1_boot_first_20261207/NEXT_OWNER_TEST.md)).
It has not run on hardware. The text below dated 2026-12-05 is history.

2026-12-05 status. The owner observed the Boot Probe's repeating red pair before and
after the verified BL702 update. Seeed v2.0.1 gates CDC forwarding on DTR. The next
owner decision is a single receive-only COM6 open with DTR asserted on that installed
probe. Original Birdhouse boot and inference remain unverified. [UART recovery and observation table](../../docs/research/birdhouse_v1_uart_recovery_20261205/NEXT_PHYSICAL_TEST.md)

## Layout

| Path | Content |
|---|---|
| `birdhouse/` | The module linked into the vendor firmware: capture, PDM adapter, runtime, model wrapper, diagnostics, Himax glue, operator overlay, build overlay |
| `boot_first/` | Full application without the vendor scenario app: own entry point, bounded console, capture gate and PDM guard around the `birdhouse/` modules. Build with `tools/himax/sdk_make.sh <out-dir> BH_BOOT_FIRST=1 -j8`; audit with `tools/himax/boot_first_audit.py`. [Implementation](../../docs/research/birdhouse_v1_boot_first_20261207/BOOT_FIRST_IMPLEMENTATION.md) |
| `boot_probe/` | Optional V1.1 ARC diagnostic with a Himax LED pattern and UART1 heartbeat. The [build report](../../docs/research/birdhouse_v1_postflash_diagnosis_20261205/BUILD_VALIDATION.md) records its offline package. |
| `uart_probe/` | Conditional V1.1 transport diagnostic with bounded UART1 writes, transmit-empty observation, red status codes and a short identity request. [Offline validation](../../docs/research/birdhouse_v1_uart_recovery_20261205/BUILD_VALIDATION.md) |
| `tests/` | Host tests: emulation of the vendor audio library, capture/adapter/runtime suites, inference test on the vendor TFLite Micro sources |
| `experiments/` | Earlier step-by-step experiments (stage 24–50). Superseded and kept for history; not part of the candidate. The stage50 build could not run the model (see the reports). |

Tools live in `tools/himax/`. Reports and evidence live in
`docs/research/birdhouse_v1_implementation_20261111/`.

## How it attaches to the vendor firmware

The vendor Edge Impulse application is built unmodified from the SDK under `.local-tools/` (not
published). The module is added by `birdhouse/build/birdhouse_overlay.mk`:

- an include directory placed before the vendor include path re-enables the INT8
  `FULLY_CONNECTED` kernel that the vendor configuration disables;
- two functions are interposed with the linker's `--wrap`: the vendor main loop's
  `is_inference_running()` (used as the poll hook) and `hx_drv_pdm_deinit()` (to see PDM FIFO
  recoveries);
- `AT+BIRD*` commands are registered on the vendor console.

## Commands

```
python3 tools/himax/run_offline_checks.py     # everything: audits, host tests, build, packaging checks
make -C firmware/himax_arc/tests run-all      # host tests only
tools/himax/sdk_make.sh <out-dir> -j8         # firmware ELF only (out of tree)
```

None of these commands programs a device. The packaging step runs in a sandbox, refuses to run
while a Grove device is attached, and leaves its output under `.local-tools/`.

## What is and is not verified

Verified offline: operator coverage and configuration, inference on the vendor TFLite Micro
sources with reference kernels (28 inputs, bit-exact with TensorFlow Lite), capture logic against
an emulated audio library, memory map, hooks at their call sites, image layout and UF2 format.

Not verified: execution of the ARC MLI kernels, real PDM audio, timing, interrupt behaviour,
stack depth, and every step that involves the board. The candidate carries self-tests and
diagnostics to answer those on first use.

Do not flash without the gates in `OFFLINE_VALIDATION_REPORT.md` section 9.
