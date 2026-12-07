# First physical capture: baseline and readiness

2026-12-07. Offline review for one owner test. No board, serial, USB or capture action was performed, and none is authorised by this document.

## Decision

**FIRST_CAPTURE_PLAN_READY_FOR_SEPARATE_OWNER_APPROVAL.** The [plan](WINDOWS_OWNER_CAPTURE_PLAN.md) is ready to be reviewed. It is **not cleared to execute**:

| Prerequisite | Status observed in this mission |
|---|---|
| P-SEC: real-time protection on; detection reviewed under the applicable IT policy | **UNVERIFIED.** Last report: protection switched off to run the identity script; restoration requested, not reported; no review reported; false positive not established |
| P-HOST: approved terminal with the planned settings | **UNRESOLVED.** Capability read from the official Tera Term 5.7.1 manual and source; nothing checked on the owner PC; RTS cannot be observed independently |
| P-AUTH: written authorisation for one capture on this build | **NOT GIVEN** |
| P-STATE: board as the identity test left it | **UNKNOWN** until observed: LED check in part 1, then steps 1 and 2 of the plan |

If the owner declines the security review or the hardware risk, stop at identity. That milestone stands on its own.

**No further firmware transfer is needed.** The installed build already contains the whole capture path and passed identity. Another write would add risk (no qualified rollback) and no evidence this test needs. Nothing was rebuilt.

## Baseline

| Item | Value |
|---|---|
| Installed build (reported by the board) | `BHF1-1a2f50dce4f6e80a` |
| UF2 | 958,464 bytes, SHA-256 `e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58` |
| Model | 59,760 bytes, SHA-256 `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55` |
| Physical evidence | [Identity milestone](../birdhouse_v1_boot_first_20261207/PHYSICAL_IDENTITY_MILESTONE_20261207.md), commit `3f96312`: owner-reported `IDENTITY_MATCH`, `IDLE`, PDM never initialised, two blinks |
| Engineering reference | commit `8a8c777`, [offline validation](../birdhouse_v1_boot_first_20261207/OFFLINE_VALIDATION.md) |

Checked offline in this review:

- The current sources hash, by the recipe in `tools/himax/sdk_make.sh`, to `1a2f50dc…28da`, and `firmware/` and `tools/` were unchanged since `8a8c777` when reviewed. The source review therefore applies to the installed build.
- The preserved private UF2 still has the size and hash above.
- The identity reply reconstructed from the sources (13 lines, 1,281 bytes) plus one boot line with `n=261` (72 bytes) is 1,353 bytes: exactly the `RX_BYTES` the owner reported.
- Microphone initialisation: `PdmInitOnce()` makes the same two library calls as the vendor application's `ei_microphone_init()` (private vendor source read, nothing copied). This is no evidence that the microphone works.

## Capture contract, from source

| Board state | LED (blinks per 2 s) | Leaves by |
|---|---|---|
| After boot | 1 | a fully transmitted identity reply |
| Identity served | 2 | `AT+BIRDDMA=1` → `arm_rc=0` |
| Armed | 3 | `AT+BIRDRUN=1` |
| Capturing and processing | steady on | automatic |
| Attempt over | 4 | nothing until the next boot |
| Transmit fault | fast | nothing until the next boot |

- **The identity gate is already open.** `identity_served` is kept until reboot, so after the identity test the board accepts an arm without a new query (`bf_console.cc` `Info`, `DmaArm`). Checking identity again is the operator's gate, not the board's.
- **A repeated identity does not show that the board did not restart.** The idle fields are the same after a reboot. Restart indicators are the LED (one blink) and the repeating boot line, which stops at the first received line. Their absence is consistent with continuity and does not prove it.
- Arming changes flags only. There is no disarm.
- One attempt per boot. `run_attempted` is set before model and PDM initialisation (`RunOnce`). Refusals −3, −4, −1, −7 happen before that; −6 and −5 use up the attempt. The plan permits no retry in any case.
- The run reply is `MODEL`, then `PDMINIT`, then `RUN`. Capture starts on the next main-loop pass.
- Nothing is printed between start and stop. Commands received during capture **are executed** (`AT+BIRDSTOP` would cancel), hence send nothing.
- Stop, the 512 ms observation, feature extraction, inference and the report happen in one main-loop pass (`bh_runtime.cc` `FinishCapture`, `bh_pdm_port.cc` `DiagObserve`). The LED is not updated meanwhile: a steady LED does not tell capture from stop, observation or computation, and says nothing about quiescence.
- `COMPUTE` is printed for failed runs too (`RuntimePrintResult`). `state=DONE` is the success marker; `decision` appears only with `quality=CLEAN`.
- `AT+BIRDDMA?` prints stored records only and is refused silently while a run is active. The plan offers it only after a complete report **and** the four-blink state, which shows that the main loop returned. It is not offered after a refusal, silence, a partial report or a transmit fault.
- After a capture the board reports `pdm=QUARANTINED` and `pdm_faulted=1`. That is the one-shot quarantine, not by itself an error.
- 34 rows: one before stop, one directly after, 32 at 16 ms steps. Criteria are in [result interpretation](RESULT_INTERPRETATION.md#dma-shutdown-observation), unchanged.

## The historical capture line is superseded

The inactive PowerShell line in [NEXT_OWNER_TEST.md](../birdhouse_v1_boot_first_20261207/NEXT_OWNER_TEST.md) keeps a correct command order, but must not be used:

1. Its text says the repeated identity proves there was no restart. It cannot. The line also ignores boot lines, so **after a restart it would still arm and run**.
2. It compares only the build field and the last state line, not the source and model hashes or the other zero-state fields.
3. It reports `RESULT_RECEIVED` for any `COMPUTE seq=1` line, including a failed run.
4. Its expected run reply omits the `MODEL` line.
5. It is a long one-line PowerShell script of the same kind as the one the antivirus blocked.

## Residual risks

Unchanged from the [PDM decision](../birdhouse_v1_boot_first_20261207/PDM_SAFETY_DECISION.md); host fakes and disassembly are not hardware proof.

- **An interrupt that never deasserts** (error path, P4) starves the main loop. Nothing in the firmware can recover; there is no watchdog. A hardware stall in a register access is the same.
- **P1 is not closed.** Late completions are swallowed once stop begins; in-flight transfers, bus drain and the effect of the vendor stop are unverified.
- The ready wait is bounded at 100 ms; the real ready time is unknown. A slow block is refused and the attempt is spent.
- Vendor fault and assertion messages are silent.
- Stack depth for capture and inference is unproven (940 of 8,188 bytes covers the identity path only).
- Audio may arrive and be wrong: rate, channel and gain are unqualified.
- No exact rollback is qualified. No decision to reset or remove power after a hang is made in advance.
- The planned terminal has not been used with this board. What Windows and the driver do with DTR and RTS between opening the port and applying the settings is not documented; step 1 of the plan would show a restart. A stray byte at connect would make the first command fail; that ends the session with the capture gate unchanged.
- The vendor I2C slave stays open: connect no external master.

The targeted review found no further hardware-dependent concern that changes readiness. It was not a new full audit.

## Not included: model self-test

`AT+BIRDSELFTEST` runs the model without the microphone and compares its output with reference values: the only available on-board numeric check. It is not part of this plan, because it would change the expected state values and add a step never run on hardware. **After any capture the board refuses it (`ERROR busy`) until the next boot.** An owner who wants that evidence from this boot has to ask for a revised plan before the capture.

## Model and effort evidence

| Evidence | Value |
|---|---|
| Requested by the [launcher](../../../scripts/agents/launch_birdhouse_first_capture_sonnet55.sh) | `--model claude-sonnet-5-5 --effort xhigh --permission-mode auto`, `CLAUDE_CODE_EFFORT_LEVEL=xhigh` |
| Claude Code version | 2.1.337 |
| Seen locally | flags on the parent process match; variable is `xhigh`; the client's session record shows model `claude-sonnet-5-5` and effort `xhigh` on all 100 assistant records present when checked; the session instructions name Sonnet 5.5 |
| Owner readings of `/status`, `/model`, `/effort` | not provided to this session: **unknown** |
| Actual service-side model and effort | **not verifiable from here** |
| Substitution or fallback observed | none |

## Tests run in this mission

Host only, from unchanged sources, built into a temporary directory.

| Test | Result |
|---|---|
| Native `boot_first` | 188 of 188 checks |
| Native `capture` | 281 of 281 |
| Native `pdm_diag` | 266 of 266 |
| Native `runtime` | 466 of 466 |
| `test_boot_first_scripts.js` (historical lines as written) | 11 of 11 |
| `test_boot_first.py` with the host build | 46 run: 29 passed, 17 skipped (need the ARC build) |
| `test_first_capture_plan.py` (new: this plan against the sources) | see [summary](results/summary.json) |
| Temporary transcript harness over the real dispatcher | success, error interrupt, ready timeout, start failure, deadline, stray byte; used for the reply syntax, not committed |

Not rerun: ASan/UBSan builds, binary audit, operator contract, packaging and the other suites of the [offline validation](../birdhouse_v1_boot_first_20261207/OFFLINE_VALIDATION.md).
