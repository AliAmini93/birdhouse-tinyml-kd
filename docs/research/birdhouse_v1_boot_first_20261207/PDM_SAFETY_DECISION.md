# PDM safety decision

2026-12-07. **Decision: capture stays closed by default, is reachable once per boot through an explicit sequence, and is offered for owner review only.** The software hazards identified in the linked SDK are bounded or removed. Hardware behaviour is unverified, so this is not a claim that capture is safe or will work.

Evidence is of two kinds only: disassembly of the linked ARC image, and host tests against fakes of the driver and registers. Neither is a hardware result.

## Hazards and treatment

| Hazard (original application) | Treatment | Evidence | Still open |
|---|---|---|---|
| **P4**: `io_pdm_rx_open` waits for the ready bit without limit | Replaced by `__wrap_io_pdm_rx_open`: same stores, handler installs, single interrupt enable and enable write in the same order; wait limited to 4,000,000 polls and 40,000,000 TIMER_1 ticks (100 ms) | vendor function not linked; both constants audited; host: stuck bit, stopped timer, late success | real ready time unknown: a slow block is refused. Equivalence to the vendor function rests on disassembly |
| **P4**: error callback de-initialises and restarts audio from interrupt context | Callback registration is wrapped; the vendor receive callback is reached only through `RxGuard`, the vendor error callback is never installed. `ErrorGuard` only records and fails the attached capture | one registration path, no stored pointers, `deinit` reachable only from the uninstalled callback; host: error before, during and after start | see error interrupt below |
| **P4**: start status lost (`ei_microphone_init`) | `PdmInitOnce()` returns a named status and checks table, return code, open and registration counts and installed pointers; anything else closes the driver and refuses the run | host: table mismatch, library failure, missing interposition | — |
| **P1**: a pending completion after stop re-arms DMA | Existing one-shot permanent quarantine kept. In addition, once stop begins `RxGuard` no longer enters the vendor callback, which is the one identified path that re-arms DMA (`hx_drv_pdm_init_transfer`). The interrupt is still cleared by the driver ISR and counted | quarantine flag is set with interrupts masked before the vendor stop, on a single core; host: late completion swallowed, counted, no re-arm | **not declared closed**: in-flight transfers, bus drain and the effect of the vendor stop are hardware behaviour |
| Unsupported repeat capture | One accepted `BIRDRUN` per boot, including failed ones; no command clears the quarantine; no retry | host: ready timeout, partial start, stop failure | — |
| Partial data reaching the model | Inference only after 80,000 retained samples with no capture error | existing capture/runtime tests plus boot-first cases | — |

Interposition errors are fail-closed: a mismatch of the driver table (base, channel, DMA 4, IRQ 69/70/71, ISR addresses) refuses before anything is written.

## Capture gate

1. No audio or PDM initialisation at boot, by constructors, by the boot line or by identity.
2. `AT+BIRDRUN` is refused without a served identity (−3), without `AT+BIRDDMA=1` (−4), after use (−1), after a transmit failure (−7).
3. Model arena first (−6), then PDM initialisation (−5), then the one run.

## Waits on the capture path

The audit computes true control-flow cycles in every function reachable by direct calls from the capture-path roots and requires exactly the [reviewed set](../../../tools/himax/boot_first_reviewed_loops.json):

| Function | Cycles | Bound |
|---|---:|---|
| `__wrap_io_pdm_rx_open` | 1 | the two ready limits |
| `bh_port_pdm_stop` (with observation) | 3 | fixed arrays; 1,000,000-poll budget; code equal to the original build |
| `pdm_rx0_rx_ISR` | 1 | programmed-I/O branch only; the table check requires DMA channel 4, whose branch has no loop |
| `hx_lib_audio_start` | 1 | number of DMA blocks (4) |
| `dmac_reserve_channel` | 1 | 16 channels |
| `bh::Capture::OnBlocks` | 1 | delivered blocks × frames |
| `memcpy`, `memset` | 1 each | caller length |
| `xvprintf`, `xputs` | 1 each | constant string; output dropped |
| `_arc_exit_halt` | 1 | deliberate halt after a failed library assertion; not reachable with the fixed configuration |

Register-indirect transfers on that path are also a reviewed set: switch tables, the four callbacks (each itself a root), the dropped console output, and the clip handler below. `AUDIO_IF_PDM` selects the PDM branch; I2S functions remain statically reachable and are not executed.

## Error interrupt

From the disassembly of the vendor `pdm_rx0_err_ISR`: it disables DMA channel 4 and clears its DMA interrupt, writes the status clear register, zeroes the control and enable registers, calls the error callback (`ErrorGuard`), and reads one status register. Nothing reopens the block. If the error arrives while idle, the run is refused; during a start it stays pending until the capture owner is published, then fails that capture.

**Unverified:** whether those writes drop the interrupt line on this hardware. If it stayed asserted, the main loop would not run, and **nothing in this firmware could recover**. There is no watchdog claim.

## Dormant vendor defect found

`pdm_rx0_clip_ISR` tests the error-callback pointer and then jumps through the clip-callback pointer, which nothing sets. Executing it would jump to address zero. The clip interrupt (71) is never enabled: interrupts start disabled and the only PDM `int_enable` is the error interrupt (70), as in the vendor function. The audit and a host test now require this. The original application had the same code.

## Shutdown observation

The 34-row sample, clock, budget and pass/fail/inconclusive rules are unchanged, and the code equals the original build. Two notes:

- A late completion is now swallowed before the vendor callback, so it appears as a growing `late` count (still FAIL) without a following `post_enable`.
- Per-poll time on hardware is unmeasured. If 1,000,000 polls take less than the 512 ms window, the result is `INCONCLUSIVE` with `budget=1`. The budget was not raised to force a verdict.

`PASS_SAMPLED_ONLY` means sampled quiet, not a closed race.

## Residual risks the owner would accept with a capture

An interrupt that never deasserts; a hardware stall inside a register access; a fault inside vendor code with silent output; a ready time above 100 ms (refused); audio that is delivered but wrong (rate, channel, gain are unqualified); unbounded behaviour outside the reviewed closure reached only through hardware faults.
