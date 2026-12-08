# First real audio capture — baseline and readiness

2026-12-08. Offline preparation for **one** owner-operated microphone capture with end-to-end inference on the firmware that is already running. No board, serial port or microphone was accessed. No firmware, model, arena size or threshold was changed, and no new image exists.

**Status: `CAPTURE_PROTOCOL_OFFLINE_READY_FOR_OWNER_REVIEW`** — conditional on six owner gates, none of which this review can satisfy. It is not `READY_TO_CAPTURE`, and **no capture is authorised by this or any other document here.**

| Question | Answer |
|---|---|
| Is the running image sufficient for one capture from its present state? | **Yes.** No firmware change is needed. No blocker was found in the code |
| Is there a protocol for that state? | Yes, inactive: [NEXT_OWNER_CAPTURE.md](NEXT_OWNER_CAPTURE.md) |
| May it be executed? | **Not on the strength of this review.** See "Three separate things" |

Documents: [capture contract for this state](POST_SELFTEST_CAPTURE_CONTRACT.md) · [offline validation](OFFLINE_VALIDATION.md) · [owner protocol](NEXT_OWNER_CAPTURE.md) · [result interpretation](RESULT_INTERPRETATION.md) · [summary](results/summary.json).

## Three separate things

**1. Engineering readiness (this review).** The sources of the running build were followed from the reported state through arm, run, capture, stop, feature extraction, invocation and report. A host test that starts from exactly that state passes in four variants. The protocol's expected lines are tested against the console's real output. Conclusion: the image does what the protocol expects, on a PC. That is all "ready" means here.

**2. Physical permission (the owner).** Whether the one attempt is spent, when, and with what sound. Whether the listed risks are accepted. Arming and running are two separate decisions inside the protocol. This review gives none of them.

**3. Security prerequisites (the owner and the PC's policy).** The antivirus alert raised earlier on the Windows PC is unresolved. This review did not examine that PC, claims no clearance, suggests no exclusion and does not reuse the flagged script. Protection status and policy review need the owner's own confirmation before any physical step.

## Baseline that was verified

All of it read from preserved files and the working tree; nothing was rebuilt.

| Item | Verified value |
|---|---|
| Physical evidence commit | `fd248aae83f43217e118fcd6140dfe6da6180b62` (ancestor of this work) |
| Firmware engineering commit | `11b086e3e344947b08c88eb383f850f4345eae2f`; `firmware/` and `tools/` unchanged since |
| Build identity | `BHF1-2bd9272eea95ad35`, source SHA-256 `2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa` — recomputed from the working tree with the build's own recipe, and equal to the preserved `bf_build_id.h` |
| UF2 (private) | 853,504 bytes, SHA-256 `e3359a3f1e111a2716f662af9173bb6ed41e626be9a61176023cae2870298b42`; second packaging run identical |
| ELF (private) | 955,664 bytes, SHA-256 `381b396b6ec31d0b9ddbc6933db78ee156d2c9b456d4644b8abe888230e41e2c`; second build identical |
| Map, packed image (private) | SHA-256 `1198a3e1…fdd666`, `2d970291…7e10aa` |
| Vendor SDK | commit `9dc2370d4dc269dc4bcafcf0354b8f745d08801f`, pristine |
| Model | 59,760 bytes, SHA-256 `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55`, CRC-32 `7ae54f96`; the same bytes in the source array, in the exported model file and (per the audit) in the ELF |
| Decision contract | 80,000 mono samples at a configured 16,000 Hz; 40 × 249 log-mel, FFT 512, window 400, hop 320; mean −9.193479537963867, std 3.789201021194458; INT8 threshold 45 (probability 0.673462986946106) — unchanged |

The binaries are private and are not published. Their hashes were the same after this work as before it.

## The state this is written for

Reported by the owner on 2026-12-08 after the model-only self-test ([report](../birdhouse_v1_model_init_fable52_20261207/PHYSICAL_MODEL_ONLY_VALIDATION_20261208.md)): `state=DONE pending=0 seq=8`, `ready=1`, `invokes=8`, `invokes_ok=8`, `stage=READY locked=0 selftest=PASS`, `features_valid=1` (the synthetic input of step 8), `pcm_valid_samples=0`, arena 147,404 of 262,144, stack high-water 1,172 of 8,188, PDM `NEVER_INITIALIZED`, `armed=0 run_attempted=0`, red LED five blips.

These are owner reports, **not a new reading**. Nothing was sent to the board for this review. If the board has since lost power or shows another state, the protocol does not apply; that needs a separate review, not a second self-test.

## Why the existing image is sufficient

Details and code references are in the [contract](POST_SELFTEST_CAPTURE_CONTRACT.md).

| Asked | Found |
|---|---|
| Do arm and run accept this state? | Yes. Identity is already latched for this boot; arming sets flags; the run gate passes |
| Is model bring-up repeated? | No. The ready model is reused without a print; node and arena figures do not change. **The run reply therefore has two lines, not three** |
| How is the old result invalidated? | When the capture starts, the result record is cleared, `seq` becomes 9, and features and PCM are marked invalid before anything else |
| Sequence, source, counters | `seq=9 source=MIC`; `invokes` and `invokes_ok` both 8 → 9, on success only; `selftest=PASS` stays as a latch and is not a new test |
| Are the features replaced? | Yes, all 9,960, by features computed from the captured samples; shown on the host against an independent computation |
| Can synthetic input be mistaken for audio? | Not in a started capture: no failing case leaves a stale result. **But a refused run leaves `state=DONE`, four blips and the self-test's `BIRD` result on the board**, honestly labelled `seq=8 source=REFERENCE`. The protocol accepts a result only with `seq=9 source=MIC` |
| One attempt? | Yes. Every later run is refused; no command clears the quarantine; nothing restarts by itself |
| Failure behaviour | Every bounded failure prints a `FAILED` report naming its stage, with no output and no decision. An invocation failure also locks the model |

## Safeguards in the capture path, and their limits

Unchanged code, confirmed in the binary by the 2026-12-07 audit (175 of 175 checks) and exercised again on the host.

- **P4, blocking paths.** The vendor PDM open is replaced by one with a bounded ready wait (4,000,000 polls or 40,000,000 timer ticks). The vendor's receive and error callbacks are behind guards; a PDM error interrupt fails the capture and is not followed by a reopen. The capture has an 8 s deadline. **Limit:** these bound the loops that were reviewed. A stall inside the vendor driver, an interrupt storm or a bus stall is not bounded, and there is no watchdog.
- **P1, re-arm after stop.** The capture is detached before the vendor stop; PDM is then quarantined for the boot; a completion interrupt that arrives later is swallowed before the vendor callback, which is what would re-arm the transfer, and is counted. **Limit:** this removes the known re-arm path. It does not prove the DMA controller idle.
- **Shutdown observation.** 34 records: one before the stop, one after, 32 at 16 ms. **Limit:** 512 ms, sampled. Channel enable, pending CPU interrupt, bus drain and same-value writes are unobservable and printed as such. The best class is `PASS_SAMPLED_ONLY`; the firmware's own word is not accepted without the row rules.

## Timing, observation window, memory

- **Timing.** Capture 5.25 s nominal (8 s deadline), stop and observation 0.51 s, invocation about 1.29 s. The invocation figure is the physical self-test's and is evidence for that stage only. Feature extraction has **never been timed on this processor**. Expected from run to report: about 7 to 9 s. The protocol's bound is 60 s; it is an observation bound, after which the state is called unknown, not a time after which anything becomes safe.
- **Observation window.** Unchanged: 512 ms covers eight DMA block periods of 64 ms. Adequate for "sampled", by construction not for more.
- **Memory.** The arena is not touched again. PCM, DMA ring and feature buffers are static. Stack: 1,172 of 8,188 bytes reached so far; the capture adds the interrupt path; the audit's frame inventory is partial and not a bound. The reply after the capture reports the new high-water mark.

## The serial client

The owner prefers the interactive Windows PowerShell session used on 2026-12-08. Its requirements are listed in [Gate 2](NEXT_OWNER_CAPTURE.md#gate-2--the-serial-client) as properties to confirm, not as a script. Three of them are new for a capture and come from the code and the bridge behaviour:

- **One open for the whole procedure.** The bridge forwards nothing while the port is closed and the board does not wait, so the report must not be sent into a closed port. Separate sessions per step, as on 2026-12-08, are not adequate.
- **A larger receive buffer.** The shutdown observation is about 4.2 kB in one burst, above the 4,096-byte default of the .NET serial port.
- **Carriage return.** A line feed alone does not end a command on this board, and the next command is appended to it (host-tested).

**What could not be qualified offline, exactly:** (a) the commands of the 2026-12-08 session are private and were not reviewed, so whether that session meets the requirements is the owner's confirmation; (b) the PC's serial driver was not tested with the 4.2 kB reply; (c) whether the applicable security policy permits this use is not this review's to say. Until the owner confirms these, the client is not qualified and the protocol must not start.

## What was validated and what was not

Validated on a PC ([details](OFFLINE_VALIDATION.md)): the state transition, counters, replies, LED states, quarantine and every reachable failure report, with the board's own sources; fresh features and outputs against librosa and the TensorFlow reference kernels for six synthetic stimuli; the protocol text against the console's real output.

Not validated, and not claimed: the microphone, PDM block, DMA controller and board clock; feature arithmetic and its duration on the ARC core; full DMA quiescence; a stack bound; the Windows host and the serial session; sample rate, level, channel or accuracy.

## Unresolved before any physical capture

1. Host security review of the earlier alert, and protection confirmed on (owner; Gate 1).
2. The serial session confirmed against the requirements (owner; Gate 2).
3. The risks accepted in writing for this one capture (owner; Gate 3).
4. Uninterrupted power and five blips confirmed (owner; Gate 4).
5. Sound and consent decided (owner; Gate 5).

None of these is an engineering defect, and none can be closed from here.

## Session record

Requested: interactive Claude Code, model `claude-fable-5-2`, effort `xhigh`, permission mode `auto`. Local settings seen by the session: Claude Code 2.1.339, command-line entry point, attended; the session reports its model as `claude-fable-5-2`; the effort variable is `xhigh`; the permission mode was requested by the launcher and cannot be read from inside. Which backend actually served the requests is **unknown** to this review. Only the fixed research Python was used; nothing was installed.
