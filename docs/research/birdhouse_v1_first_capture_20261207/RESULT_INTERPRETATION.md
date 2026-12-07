# What one capture can and cannot show

2026-12-07. Rules fixed before any capture. Meanings come from the sources of build `BHF1-1a2f50dce4f6e80a`; nothing here is a hardware result.

## Stimulus

A normal quiet room, or, if the owner wants a signal, a looping non-sensitive recording of birds from a speaker, started before the run command. No identifiable speech. Nothing is stored or exported: no `AT+BIRDPCM`, no `AT+BIRDFEAT`, no host recording. The samples stay in board RAM.

One 5 s capture is a plumbing test. It is **not** a classification accuracy experiment: neither `BIRD` nor `NON-BIRD` is a pass or a fail.

## Five different things

| Stage | Evidence | Means | Does not mean |
|---|---|---|---|
| Run request accepted | `RUN queued=1 rc=0` | The gates passed and one run is queued | That capture started |
| PDM initialisation | `PDMINIT status=READY` | The block reported ready under the guard | That the microphone delivers audio |
| Completion | `COMPUTE` line | The report has ended | Success: failed runs print it too |
| Inference success | `RESULT ... state=DONE` | Capture, stop, features and model invocation all returned success | A valid decision or correct numbers |
| Diagnostic result | `DMA ... result=` | What was sampled for 512 ms after the stop | That DMA is quiescent |

## Report fields

| Line | Expected | Notes |
|---|---|---|
| `PDMINIT` | `status=READY audio_rc=0 open_calls=1 register_calls=1 errors=0 suppressed_rx=0` | `ready_polls` (limit 4,000,000) and `ready_ticks` (limit 40,000,000, nominally 100 ms): record them, the first measurement of the real ready time. Other status values: `TABLE_MISMATCH`, `READY_TIMEOUT`, `INIT_FAILED`, `GUARD_MISSING`, `ERROR_INTERRUPT` |
| `RESULT` | `seq=1 source=MIC`; `thr_q=45` | `BIRD` if `out_q >= 45`, else `NON-BIRD` (threshold 0.673462986946106, output p = (out_q + 128) / 256). `p_x10000` is that p × 10000, truncated. `decision=NONE` unless `quality=CLEAN` |
| `CAPTURE` | `samples=80000` (mono), `fifo=0`, `per_cb=2..2` | Nominal: `callbacks=41 blocks=82 settle=2 used=79 late=1`. The **left** channel is kept. 16 kHz is the configured rate; no external reference measures it |
| `TIMING` | `intervals=40`, `min_us`/`max_us` near 128000, `nominal_span_us=5120000` | Judged against the board's own clock. In a failed run `span_us` can print 4294967295: meaningless |
| `CHANNELS` | two mean magnitudes | Descriptive. A silent left channel with a live right one means the wrong channel is kept |
| `PCM` | present only for `state=DONE` | Descriptive; no level or gain limit is qualified |
| `COMPUTE` | always last | `capture_us` nominally about 5.25 million (the board clock can be off by one 1 s tick). `preprocess_us`, `invoke_us`: never measured on hardware. `arena_used` was 148800 on the host; the board value may differ |

Quality, from `JudgeCapture` in `bh_capture.cc`:

- `SUSPECT`: a FIFO event, a wrong sample count or batch size, no measurable interval, or interval spread above 16000 µs.
- `CLOCK`: spacing is regular but timing is unverified (clock steps, anomalies, or mean spacing more than 1 % from 128000 µs). This is quite possible on a first run and is not a reason to rerun.
- `CLEAN`: none of the above. It says nothing about the content of the audio.

## Capture and inference class

Take the first row that applies.

| Class | Evidence required | Supports | Does not support |
|---|---|---|---|
| `NOT_RUN` | Stopped before the run command | Nothing about capture | |
| `UNKNOWN_STATE` | No complete report within 30 s | Only what was printed | Whether it hung, crashed or was slow |
| `RUN_REFUSED` | `RUN queued=0` and `GATE refused=` | No capture, no inference. `model_init` (rc −6) and `pdm_init` (rc −5) use up this boot's attempt; `PDMINIT status=` says why the latter | |
| `INCONCLUSIVE_REPORT` | Incomplete or garbled report, or any contradiction listed below | Nothing positive | |
| `FAILED` | Complete report with `state=FAILED stage=...` | A bounded, reported failure. No result from this audio | A valid inference |
| `SIGNAL_DEGENERATE` | `state=DONE` and `PCM min` equals `max` | The code path ran to the end | A working microphone path. The output and any decision are meaningless, even with `CLEAN` |
| `INFERENCE_DECISION_WITHHELD` | `state=DONE`, 80000 samples, signal not constant, `decision=NONE`, quality `CLOCK` or `SUSPECT` | 80000 samples were collected and one model invocation returned success | Continuous audio, correct rate, a decision |
| `CAPTURE_AND_INFERENCE_OBSERVED` | `state=DONE`, 80000 samples, `fifo=0`, signal not constant, `quality=CLEAN`, decision consistent with `out_q` | One capture of 80000 samples, regular by the board clock, and one on-device inference | Correct amplitude, channel, rate or gain; correct numerics; accuracy |

`state=DONE` is printed only if the capture had no error, the stop call returned success, feature extraction succeeded and the model invocation returned success. The `COMPUTE` line alone shows none of this.

Failure stages: `MODEL_INIT`; `PDM_START` (detail −2 callback registration, −3 audio start); `CAPTURE` with `LIBRARY_ERROR`, `BAD_BLOCK`, `FIFO_OVERFLOW` (includes a PDM error interrupt) or `TIMEOUT` (no complete data within 8 s); `PDM_STOP`; `PREPROCESS`; `INVOKE` (invocation attempted and failed).

Contradictions: `seq` not 1; `source` not `MIC`; `state=DONE` with other than 80000 samples or without a `PCM` line; `BIRD` with `out_q < 45` or `NON-BIRD` with `out_q >= 45`; a decision with quality other than `CLEAN`; `thr_q` not 45.

## DMA shutdown observation

Reported separately from the class above. The acceptance table of the [2026-11-13 protocol](../birdhouse_v1_pdm_quiescence_diagnostic_20261113/WINDOWS10_SINGLE_CAPTURE_PROTOCOL.md#acceptance-table--evidence-for-this-one-instrumented-execution) applies **unchanged**. Apply it to the printed rows; the firmware label alone is not enough (it does not check that a capture progressed).

**FAIL** (takes precedence over anything incomplete): in a post-stop row (phase 1 or 2) `busy=1` or `irq=1`; `post_enable=1`; a timed row whose `late` differs from the phase-1 row; a timed row with `changed_words>0`; `complete` going 0 → 1 after phase 1. In this build a late completion is swallowed before the vendor callback, so it shows as a growing `late` count without `post_enable`.

**PASS_SAMPLED_ONLY** needs all of: no failure witness; real capture progress; `finished=1 window=1 clock_bad=0 budget=0 stop_rc=0`; 34 rows (phase 0, phase 1, 32 of phase 2); `valid=15` on post-stop rows; last `us` at least 512000; `gap_us` at most 32000. `complete=1` throughout is history, not a failure.

**INCONCLUSIVE**: everything else, including no records, `NOT_FINISHED`, an error status, `budget=1` (possible: the time per poll was never measured) or a stop failure without a failure witness. Also if your own timing contradicts the window.

`during_enable=1`: the explanation of the stop interleaving is inconclusive; keep the line. Also record `late` of rows 0, 1 and 33: a completion swallowed before the first post-stop row raises all later counts equally and is not flagged by the rule above.

## Overall disposition

| Capture class | DMA | Conclusion |
|---|---|---|
| `CAPTURE_AND_INFERENCE_OBSERVED` | PASS_SAMPLED_ONLY | First capture and inference observed once; sampled quiet after stop |
| `CAPTURE_AND_INFERENCE_OBSERVED` or `..._WITHHELD` | INCONCLUSIVE | Capture evidence stands at its class; shutdown behaviour unknown |
| any | FAIL | **Safety finding.** No further capture until engineering review, whatever the capture class |
| `FAILED`, `SIGNAL_DEGENERATE`, `INCONCLUSIVE_REPORT` | PASS or INCONCLUSIVE | Capture not demonstrated. Analyse before any new decision |
| `RUN_REFUSED`, `UNKNOWN_STATE` | not queried | Preserve the board state until reviewed |

Every outcome ends the experiment. A new attempt needs a new boot, a new review and a new authorisation.

## What no outcome establishes

P1 (re-arm race) or P4 (blocking paths) closed; DMA quiescence; behaviour on repetition; a stack bound; recovery from a hang; calibrated amplitude, channel, rate or gain; numerical parity of the ARC kernels; model accuracy; latency distribution; energy.

## What to record

Sound choice; LED pattern at steps 1, 3, 4 and after the report; seconds from run to report; the capture class and DMA class; the `PDMINIT`, `RESULT`, `CAPTURE`, `TIMING`, `CHANNELS`, `PCM`, `COMPUTE` lines; the DMA header and rows 0, 1, 33 plus any row that meets a failure rule; `stack_peak` of both identity replies. Keep the raw log and any screenshots private; do not commit them.
