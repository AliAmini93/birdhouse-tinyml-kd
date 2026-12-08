# What this one capture can and cannot show

2026-12-08. Rules fixed before any capture, for the [protocol](NEXT_OWNER_CAPTURE.md) that starts from the post-self-test state. Meanings come from the sources of build `BHF1-2bd9272eea95ad35` ([contract](POST_SELFTEST_CAPTURE_CONTRACT.md)). Nothing here is a hardware result. It replaces, for this state, the [2026-12-07 rules](../birdhouse_v1_first_capture_20261207/RESULT_INTERPRETATION.md), which were written for `seq=1` on a fresh boot.

**Two classes are reported, separately: the capture class and the DMA class.** Neither is derived from the other.

One 5 s capture is a plumbing test. `BIRD` is not a pass and `NON-BIRD` is not a fail. A run whose decision is withheld can still show that the plumbing works.

## Criteria

Each is checked on its own and reported as met, not met or not observable.

| # | Criterion | Evidence required |
|---|---|---|
| C1 | This is a capture result, not the self-test's | Every report line says `seq=9`; the first says `source=MIC` |
| C2 | 80000 samples | `CAPTURE samples=80000`; a `PCM` line is present; *identity after* says `pcm_valid_samples=80000` |
| C3 | Delivery as configured | `callbacks=41 settle=2 used=79 inactive=0 per_cb=2..2 fifo=0`; `blocks` = 81 + `late`, with `late=1` (or 3); `intervals=40`; `nominal_span_us=5120000` |
| C4 | Fresh features | `COMPUTE feature_crc` is neither `0605df04` (the synthetic self-test input) nor `00000000` (none computed); *identity after* says `features_valid=1` |
| C5 | Valid numeric result | `out_q` is an integer from −128 to 127; `p_x10000` equals (`out_q` + 128) × 10000 / 256, rounded down; `thr_q=45` |
| C6 | Decision consistent with the threshold | With `quality=CLEAN`: `BIRD` exactly when `out_q` ≥ 45, otherwise `NON-BIRD`. With any other quality: `decision=NONE` |
| C7 | One more invocation on the same model | `invokes` 8 → 9 and `invokes_ok` 8 → 9; `ready=1 stage=READY locked=0`; `arena_used=147404` in `COMPUTE` and in both identity replies; no `MODEL` or `MODELDIAG` line anywhere |
| C8 | Quality flag | The printed word: `CLEAN`, `CLOCK` or `SUSPECT` |
| C9 | Signal not degenerate | `PCM min` < `max`; `zeros` < 80000; `feature_crc` is not `82645b85` |
| C10 | One attempt, then quarantine | *Identity after*: `pdm_faulted=1`, `pdm=QUARANTINED pdm_open_calls=1`, `armed=1 run_attempted=1` |
| C11 | Nothing lost on the link | `rx_lost=0` in both identity replies; no `BIRDHOUSE ERROR` line; every reply has its full line count |
| C12 | Shutdown evidence | The DMA class below, and `detached_callbacks` of *identity after* equal to `late` of `row=33` |

For C5: 116 gives 9531, 45 gives 6757, 44 gives 6718, −128 gives 0. The output probability is (`out_q` + 128) / 256; the frozen threshold 0.673462986946106 is the first reached at `out_q` = 45.

For C9: `82645b85` is the checksum of 9,960 features all at the lowest value, which is what all-zero samples give; the model then answers `out_q=-100`, a well-formed `NON-BIRD`. A constant non-zero level gives other values (a constant 100 gave `out_q=-125` on the PC). **A clean-looking `NON-BIRD` is therefore exactly what a dead microphone produces.** The `PCM` line, not the decision, tells them apart.

`selftest=PASS` in *identity after* is not a criterion. It is the latch from the earlier self-test.

## Capture class

Take the first row that applies.

| Class | Evidence required | Supports | Does not support |
|---|---|---|---|
| `NOT_RUN` | Stopped before step 4 | Nothing about capture | |
| `UNKNOWN_STATE` | No complete report within 60 s of step 4, or LED and text disagree | Only what was printed | Whether it hung, crashed or was slow |
| `RUN_REFUSED` | `RUN queued=0` and `GATE refused=<reason>` | No capture, no invocation. The board still holds the self-test result (`seq=8 source=REFERENCE`) and shows `state=DONE` and four blips | Anything about the microphone. **Reading the stored result as a capture** |
| `INCONCLUSIVE_REPORT` | Report cut or garbled, or any contradiction listed below | Nothing positive | |
| `FAILED` | Complete report, `seq=9 source=MIC state=FAILED stage=<name>` | A bounded failure that was reported, and which stage ended it | A result from this audio. With `stage=INVOKE` the model is also locked |
| `SIGNAL_DEGENERATE` | `state=DONE`, and C9 not met | The code path ran to the end | A working microphone path. The output and any decision are meaningless, even with `CLEAN` |
| `INFERENCE_DECISION_WITHHELD` | `state=DONE`; C1, C2, C4, C5, C7 and C9 met; `decision=NONE` with `CLOCK` or `SUSPECT` | 80000 samples were collected and one invocation on fresh features returned success | Continuous audio, a correct rate, a decision |
| `CAPTURE_AND_INFERENCE_OBSERVED` | `state=DONE`; C1 to C11 met with `quality=CLEAN` | One capture of 80000 samples, regular by the board's own clock, and one on-device invocation on features computed from it | Correct level, channel, rate or gain; correct feature arithmetic on this processor; accuracy |

Contradictions (→ `INCONCLUSIVE_REPORT`): `seq` not 9 on any report line; `source` not `MIC`; `state=DONE` without 80000 samples or without a `PCM` line; `BIRD` with `out_q` < 45 or `NON-BIRD` with `out_q` ≥ 45; a decision with a quality other than `CLEAN`; `thr_q` not 45; `feature_crc=0605df04`; `state=DONE` with `invokes` still 8; a `MODEL` line.

Failure stages: `PDM_START` (detail −2 callback registration, −3 audio start); `CAPTURE` with `LIBRARY_ERROR`, `BAD_BLOCK`, `FIFO_OVERFLOW` (includes a PDM error interrupt), `TIMEOUT` (no complete data within 8 s) or `CANCELLED` (a command arrived during the capture); `PDM_STOP`; `PREPROCESS`; `INVOKE`. In a failed run `span_us` can print 4294967295: not a duration.

Quality, from `JudgeCapture` in `bh_capture.cc`:

- `SUSPECT`: a FIFO event, a wrong sample count or batch size, no measurable interval, or interval spread above 16000 µs.
- `CLOCK`: spacing is regular but the timing is unverified: clock steps, anomalies, or mean spacing more than 1 % from 128000 µs. Quite possible on a first run (the board clock can step by one second). Not a reason for another attempt.
- `CLEAN`: none of the above. It says nothing about what the audio contains.

## DMA shutdown observation

Reported separately. The acceptance table of the [2026-11-13 protocol](../birdhouse_v1_pdm_quiescence_diagnostic_20261113/WINDOWS10_SINGLE_CAPTURE_PROTOCOL.md#acceptance-table--evidence-for-this-one-instrumented-execution) applies **unchanged**. Apply it to the printed rows. The firmware's `result=` word alone is not enough: it does not check that a capture made progress, and it cannot see a reply that was cut on the way.

**FAIL** (takes precedence over anything incomplete): in a post-stop row (phase 1 or 2) `busy=1` or `irq=1`; `post_enable=1`; a timed row whose `late` differs from the phase-1 row; a timed row with `changed_words` > 0; `complete` going 0 → 1 after phase 1. In this build a late completion is swallowed before the vendor callback, so it shows as a growing `late` without `post_enable`.

**PASS_SAMPLED_ONLY** needs all of: no failure witness; real capture progress (C2); `finished=1 window=1 clock_bad=0 budget=0 stop_rc=0`; 34 rows (phase 0, phase 1, 32 of phase 2); `valid=15` on the post-stop rows; last `us` at least 512000; `gap_us` at most 32000. `complete=1` throughout is history, not a failure.

**INCONCLUSIVE**: everything else — no rows, `NOT_FINISHED`, an error status, `budget=1` (possible: the time per poll was never measured on the board), a stop failure without a failure witness, a reply of fewer than 36 lines, or the owner's own timing contradicting the window.

`during_enable=1`: the explanation of the stop interleaving is inconclusive; keep the line. Record `late` of rows 0, 1 and 33: a completion swallowed before the first post-stop row raises all later counts equally and is not caught by the rule above.

**After the window.** `detached_callbacks` in *identity after* is the same counter as the rows' `late`, read later. If it is larger than `late` of `row=33`, a completion interrupt arrived after the 512 ms that were sampled. The DMA class keeps its name, and this is reported next to it as `LATE_COMPLETION_AFTER_WINDOW`; it is handled like a FAIL.

`PASS_SAMPLED_ONLY` means: nothing was seen in 32 samples over 512 ms. It does not mean the DMA is quiescent. `enabled`, `cpu_irq_pending`, `bus_drain`, `same_value_writes` and `full_quiescence` are printed as `UNOBSERVABLE` because they are.

## Overall disposition

| Capture class | DMA | Conclusion |
|---|---|---|
| `CAPTURE_AND_INFERENCE_OBSERVED` | PASS_SAMPLED_ONLY | First real capture and on-device inference observed once; sampled quiet after the stop |
| `CAPTURE_AND_INFERENCE_OBSERVED` or `INFERENCE_DECISION_WITHHELD` | INCONCLUSIVE | Capture evidence stands at its class; shutdown behaviour unknown |
| any | FAIL, or `LATE_COMPLETION_AFTER_WINDOW` | **Safety finding.** No further capture until an engineering review, whatever the capture class |
| `FAILED`, `SIGNAL_DEGENERATE`, `INCONCLUSIVE_REPORT` | PASS_SAMPLED_ONLY or INCONCLUSIVE | Capture not demonstrated. Analyse before any new decision |
| `RUN_REFUSED`, `UNKNOWN_STATE`, `NOT_RUN` | not queried | Preserve the board state until reviewed |

Every outcome ends the experiment for this boot.

## What no outcome establishes

- **Sample rate.** 16 kHz is the configured rate. The timing is judged on the board's own clock; nothing outside the board measures it.
- **A calibrated signal.** No level, gain, channel or polarity is qualified. `CHANNELS` and `PCM` are descriptive.
- **Field accuracy.** One clip, of unlabelled sound, chosen for privacy rather than for content.
- **Feature arithmetic on this processor.** The features are computed on the board and not exported, so they cannot be compared with a reference. The eight self-test steps checked the model, not the feature extraction.
- **Full DMA quiescence**, P1 (re-arm race) or P4 (blocking paths) closed, behaviour on repetition.
- A stack bound, recovery from a hang, latency distribution, energy.

## Measurements this run would give for the first time

Record them; none has a qualified limit: `ready_polls` and `ready_ticks` (PDM ready time; limits 4,000,000 and 40,000,000); `capture_us` (nominal 5,248,000; the board clock can be off by one 1 s step); `preprocess_us` (never measured on hardware); `invoke_us` (about 1,293,750 in the self-test); `min_us`, `max_us`, `span_us`; `stack_peak` (1,172 before; 8,188 available); `mean_abs_left`, `mean_abs_right` and the seven `PCM` statistics.
