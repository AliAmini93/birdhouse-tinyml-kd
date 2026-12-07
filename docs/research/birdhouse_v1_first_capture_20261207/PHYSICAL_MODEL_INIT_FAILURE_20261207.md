# Physical first-run refusal — 2026-12-07

**PHYSICAL_RUN_REFUSED_MODEL_INIT_ALLOCATE_TENSORS**. This records the owner-reported physical test of build BHF1-1a2f50dce4f6e80a; not an independent hardware inspection. Historical offline readiness at 0acb7bb1661baa13d3313f93e3a417c9f9cc2e42 is preserved.

The approved Tera Term setup connected but the identity submission returned `BIRDHOUSE ERROR line=invalid`. Exact cause unknown: nonprintable byte, UART line error, or ring loss can set the invalid flag. The owner closed Tera Term; two-red-blip signature persisted. A separate PowerShell session with COM6, 921600, 8N1, no handshake, DTR=true, RTS=false, ten seconds initial quiet and one identity command returned all thirteen expected identity lines, including IDLE, PDM NEVER_INITIALIZED, pdm_open_calls=0, capture GATED, armed=0, run_attempted=0, rx_lost=0, invokes=0 and stack_peak=940. This is a departure from the terminal plan, not a proof of why Tera Term failed. The owner indicated prerequisite step completion; security review and protection are not independently verified. Do not circumvent security software.

The owner sent AT+BIRDDMA=1 once; response `BIRDHOUSE DMA arm_rc=0 capture_queued=0`, then reported three red blips. The owner sent AT+BIRDRUN=1 once, observed for 30 s, and received:

```text
BIRDHOUSE MODEL status=ALLOCATE_TENSORS arena_size=262144 arena_used=0
BIRDHOUSE RUN queued=0 rc=-6
BIRDHOUSE GATE refused=model_init
```

Four red blips reported afterward; LED did not remain steadily on. In bf_console.cc RunOnce marks the attempt used, calls RuntimeEnsureModel, and calls PdmInitOnce only on successful model initialization. The return therefore localizes failure to ModelInit's AllocateTensors(true) result, before PDM initialization and capture. The wrapper only records arena_used after successful allocation and subsequent tensor checks; zero here does not measure allocator use. No observed inference, no captured audio, no DMA-stop observation. No evidence that this failure was specifically arena capacity, operator Prepare, alignment or another TFLM defect. The board remains responsive to the extent observed; exact post-refusal state is not queried. No more commands, reset, disconnect or flash authorized. Preserve the current board and original UF2; next step targeted offline model-init recovery and a model-only validation before capture.

[Machine-readable observations](results/physical_model_init_failure_20261207.json).
