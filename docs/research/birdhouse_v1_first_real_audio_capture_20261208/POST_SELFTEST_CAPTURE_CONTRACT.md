# Capture contract from the post-self-test state

2026-12-08. What build `BHF1-2bd9272eea95ad35` does when one capture is requested **after** the model-only self-test, derived from its sources and confirmed by a host test that starts from exactly that state. Nothing here is a hardware result, and nothing here authorises a capture.

Sources followed: `firmware/himax_arc/boot_first/{bf_console.cc, bf_board.cc, bf_transport.cc, bf_pdm_guard.cc}`, `firmware/himax_arc/model_init/{mi_gate.cc, mi_model.cc}`, `firmware/himax_arc/birdhouse/{bh_runtime.cc, bh_capture.cc, bh_pdm_port.cc, bh_config.h}`, `firmware/preprocess/audio_preprocess.cc`. Host confirmation: `firmware/himax_arc/tests/test_first_real_capture.cc` ([validation](OFFLINE_VALIDATION.md)).

The earlier [first-capture plan](../birdhouse_v1_first_capture_20261207/WINDOWS_OWNER_CAPTURE_PLAN.md) was written for a fresh boot (`seq=0`, model not yet brought up) and another build. It is history. The values below are **not** that plan with 1 replaced by 9: the reply to the run command, the invocation counters, the LED sequence and the stale-data rules all differ.

## The starting state

Owner-reported on 2026-12-08 ([report](../birdhouse_v1_model_init_fable52_20261207/PHYSICAL_MODEL_ONLY_VALIDATION_20261208.md)); not read again since.

| Item | Value | Held in |
|---|---|---|
| Run state | `DONE`, `pending=0`, `seq=8` | `g_state`, `g_seq` in `bh_runtime.cc` |
| Last result | `source=REFERENCE seq=8 out_q=116 decision=BIRD`: self-test step 8 | `g_last` |
| Feature buffer | the synthetic input of step 8 (the frozen reference input, CRC-32 `0605df04`), `features_valid=1` | `g_features`, `g_features_valid` |
| PCM buffer | no valid samples, `pcm_valid_samples=0` | `g_pcm_valid_samples` |
| Model | `ready=1`, `stage=READY locked=0`, `invokes=8`, `invokes_ok=8`, arena 147404 of 262144 | `mi_model.cc` |
| Self-test latch | `selftest=PASS`, set once | `g_passed` in `mi_gate.cc` |
| Capture gate | identity already served in this boot; `armed=0 run_attempted=0` | `g_gate` in `bf_console.cc` |
| PDM | `NEVER_INITIALIZED`, `pdm_open_calls=0`, `pdm_faulted=0`, `detached_callbacks=0` | `bf_pdm_guard.cc`, `bh_pdm_port.cc` |
| Red LED | five blips every 2 s | `WrapLedOn` in `mi_gate.cc` |

The host test reaches this state the way the owner did (identity, one `AT+BIRDSELFTEST`, identity) and checks every board-independent field above before each case.

## What the three counters mean

| Field | Counts | After one successful capture | After a failed capture |
|---|---|---|---|
| `seq` | results begun: `BeginResult()` increments it when a run **starts**, not when the run command is accepted | 9 | 9 if the capture was started; **stays 8** if the run was refused |
| `invokes` (`ModelGetInfo().invoke_count`) | model invocations that returned success | 9 | 8 |
| `invokes_ok` (`ModelDiag().invokes_ok`) | the same event: `ModelInvoke()` increments both in one statement, only on success | 9 | 8 |
| `selftest=` | **a latch, not a counter and not a new test**: `PASS` once the eight steps passed; `LOCKED` whenever the model is locked; `NOT_RUN` otherwise | still `PASS` | `LOCKED` only after an invocation failure, else `PASS` |

`invokes` and `invokes_ok` are two names for one count in this build. `selftest=PASS` after a capture says that the self-test passed earlier in this boot. It says nothing about the capture.

Bring-up is not repeated. `RuntimeEnsureModel()` returns at once when the model is ready, without printing. `inits=15 prepares=15` and the arena figures do not change (asserted on the host).

## Command by command, from this state

| Command | Effect | Reply |
|---|---|---|
| `AT+BIRDINFO?` | Prints the identity. Changes nothing | 14 lines |
| `AT+BIRDDMA=1` | Sets two flags: the gate's `armed` and the observer's `armed`. No hardware access. **Cannot be undone in this boot.** The LED changes from five blips to three | `BIRDHOUSE DMA arm_rc=0 capture_queued=0` |
| `AT+BIRDRUN=1` | Marks the one attempt of this boot as used; skips model bring-up; initialises PDM once under the guard; queues one run | two lines (below) |
| *(main loop, no command)* | Starts the transfer; `seq` becomes 9; old result, features and PCM marked invalid; collects 80000 samples; stops; observes 512 ms; computes features; one invocation; prints the report | five to eight lines |
| `AT+BIRDDMA?` | Prints the stored shutdown observation. Reads RAM only (asserted: no second stop call) | 36 lines |

### The run reply has two lines, not three

```text
BIRDHOUSE PDMINIT status=READY audio_rc=0 open_calls=1 register_calls=1 ready_polls=<n> ready_ticks=<n> ready_word=<hex> errors=0 suppressed_rx=0
BIRDHOUSE RUN queued=1 rc=0
```

On a fresh boot a `BIRDHOUSE MODEL status=OK ...` line came first. Here the model is already up, so **no `MODEL` line and no `MODELDIAG` line** is printed. One of them in this reply means the board is not in the reviewed state.

Gate order in `RunOnce()`: identity (`rc=-3`), armed (`rc=-4`), attempt unused and PDM not quarantined (`rc=-1`), transmit healthy (`rc=-7`); **then the attempt is marked used**; model ready (`rc=-6`), PDM initialised (`rc=-5`). A refusal at the last two costs the attempt.

### What invalidates the old data

`StartOneCapture()` calls `BeginResult(kSourceMicrophone)` first:

```cpp
g_last = RunResult();          // out_q 0, no decision, feature_crc 00000000
g_last.seq = ++g_seq;          // 9
g_pcm_valid_samples = 0;
g_features_valid = false;
```

From then on nothing of the self-test is reported. The feature buffer still physically holds the synthetic bytes until `ProcessPcm()` overwrites all 9,960 of them, but `features_valid=0` and the dump command refuses (asserted). `ProcessPcm()` runs only after a capture without error and a successful stop.

**A refused run does not get this far.** See the next section.

## Stale data: what each outcome leaves on the board

| Outcome | `state` / `seq` | Last result | `features_valid` | `pcm_valid_samples` | `invokes` | LED |
|---|---|---|---|---|---|---|
| Not run | `DONE` / 8 | `REFERENCE seq=8` | 1 (synthetic) | 0 | 8 | five blips, or three once armed |
| **Run refused** (`rc=-5 pdm_init`) | **`DONE` / 8** | **`REFERENCE seq=8 ... decision=BIRD`** | **1 (synthetic)** | 0 | 8 | **four blips** |
| Capture failed before features (`PDM_START`, `CAPTURE`, `PDM_STOP`) | `FAILED` / 9 | `MIC seq=9 state=FAILED`, no output | 0 | 0, a partial count, or 80000 | 8 | four blips |
| Invocation failed | `FAILED` / 9 | `MIC seq=9 state=FAILED stage=INVOKE` | 1 (from this audio) | 80000 | 8 | 1 s on, 1 s off |
| Completed | `DONE` / 9 | `MIC seq=9 state=DONE` | 1 (from this audio) | 80000 | 9 | four blips |

**The second row is the trap.** After a refused run the board shows `state=DONE` and four blips, and its stored result is the self-test's `BIRD`. That result is honestly labelled (`source=REFERENCE seq=8`), but `state=DONE`, four blips or a `BIRD` alone prove nothing. A capture result is one that says **`seq=9 source=MIC`**. The other discriminators: `invokes` 8 → 9; `pcm_valid_samples=80000`; `pdm=QUARANTINED`; a `feature_crc` that is neither `0605df04` (the synthetic step-8 input) nor `00000000`.

The host test asserts for every failing case that the report contains no `source=REFERENCE`, no `seq=8`, no `out_q=`, no `decision=`, no `0605df04` and no `PCM` line.

## The report

Printed once, by the board, when the run ends. `COMPUTE` is always the last line, also in failed runs.

Completed run (`state=DONE`), six lines:

```text
BIRDHOUSE RESULT seq=9 source=MIC state=DONE decision=<BIRD|NON-BIRD|NONE> out_q=<i> p_x10000=<n> thr_q=45 quality=<CLEAN|CLOCK|SUSPECT>
BIRDHOUSE CAPTURE seq=9 samples=80000 callbacks=41 blocks=82 settle=2 used=79 late=1 inactive=0 per_cb=2..2 fifo=0
BIRDHOUSE TIMING seq=9 intervals=40 min_us=<n> max_us=<n> nominal_us=128000 anomalies=<n> clock_steps=<n> span_us=<n> nominal_span_us=5120000
BIRDHOUSE CHANNELS seq=9 mean_abs_left=<n> mean_abs_right=<n>
BIRDHOUSE PCM seq=9 crc=<hex> min=<i> max=<i> mean=<i> rms=<n> clipped=<n> zeros=<n> zero_run=<n>
BIRDHOUSE COMPUTE seq=9 feature_crc=<hex> capture_us=<n> preprocess_us=<n> invoke_us=<n> arena_used=147404
```

Where the fixed numbers come from: a block is 1,024 stereo frames; the left channel is kept; 2 settling blocks are dropped; 80,000 samples need 79 blocks; the library delivers 2 blocks per interrupt, so 41 interrupts and 82 blocks, the last one unused (`late=1`); 40 intervals of 128 ms. With `quality=CLEAN` the `CAPTURE` line is fully determined, except that one more interrupt before the stop would show as `blocks=84 late=3` (`blocks` = 81 + `late`).

Two different counters are both printed as `late`:

- `CAPTURE ... late=` is the number of delivered blocks behind the last kept sample. **1 is nominal.**
- `DMA row ... late=` is the number of completion interrupts that arrived with no capture attached. It is the same counter as `detached_callbacks` in the identity reply. **It must not grow after the stop.**

Failed run (`state=FAILED`), five lines: `RESULT seq=9 source=MIC state=FAILED stage=<name> detail=<i> <reason>`, then `CAPTURE`, `TIMING`, `CHANNELS`, `COMPUTE`. No `PCM` line. An invocation failure prints three `MODELDIAG` lines first (eight lines in all).

| Cause | `RESULT` line ends with | Notes |
|---|---|---|
| Callback registration refused | `stage=PDM_START detail=-2` | Transfer never started. The gate has still used the attempt |
| Audio start failed | `stage=PDM_START detail=-3` | The port stops and quarantines PDM |
| No audio, or it stops part way | `stage=CAPTURE detail=5 TIMEOUT` | 8 s deadline. `samples=` shows how far it got; `span_us=4294967295` is "never completed", not a duration |
| PDM error interrupt | `stage=CAPTURE detail=4 FIFO_OVERFLOW` | `fifo=1`. No reopen (asserted) |
| Vendor stop returned an error | `stage=PDM_STOP detail=-2` | 80000 samples held, **no features, no invocation** |
| A command was sent during the capture | `stage=CAPTURE detail=8 CANCELLED` | `AT+BIRDSTOP` is executed mid-capture and ends the one attempt |
| Invocation failed | `stage=INVOKE detail=10 INVOKE_FAILED` | Model locked for this boot; `selftest=LOCKED`; LED 1 s on, 1 s off |

`PREPROCESS` is a further stage name; the existing stand-ins cannot make feature extraction fail, so it was not exercised.

A completed run with irregular timing still invokes the model (`invokes=9`) but prints `decision=NONE` with `quality=CLOCK` or `SUSPECT`. For a microphone run a decision is printed only with `quality=CLEAN`.

## One attempt, then quarantine

After the run command was accepted, in every outcome:

- `AT+BIRDRUN=1` and `AT+BIRDRUN` → `BIRDHOUSE RUN queued=0 rc=-1` and `BIRDHOUSE GATE refused=run_already_used`.
- Once PDM was started: `AT+BIRDDMA=1`, `AT+BIRDSELFTEST`, `AT+BIRDSELFTEST=<n>`, `AT+BIRDSYNTH=<n>` → `BIRDHOUSE ERROR busy`.
- Nothing starts by itself: 2,000 further main-loop passes and late interrupts print nothing and start nothing (asserted). No command clears the quarantine. Only a new boot does, and a new boot also loses the self-test state.

## Commands that are not in the plan, and why

| Command | Why it stays out |
|---|---|
| `AT+BIRDSTOP` | During a capture it cancels the attempt. After one it makes a **second vendor stop call** on the quarantined block (asserted) |
| `AT+BIRDPCM=`, `AT+BIRDFEAT=` | Export the stored audio or features as text. The firmware does not forbid them after a capture; only the protocol does |
| `AT+BIRDSELFTEST`, `AT+BIRDSELFTEST=<n>` | Before the capture: eight more invocations, `seq=16` — no longer the reviewed state. After it: refused |
| `AT+BIRDSYNTH=<n>` | Before the capture: a synthetic run that leaves `pcm_valid_samples=80000` and `source=SYNTH seq=9` — synthetic audio marked valid. After it: refused |
| `AT+BIRDLAST?`, `AT+BIRDPDM?` | Read-only, but not needed: the report and the run reply already carry these lines |
| Any command while the LED is steady | Commands are executed during the capture |

## Line framing

From `ConsolePoll()`: a command is its text followed by **one carriage return**. A line feed is skipped, so carriage return + line feed is one command. A line feed alone ends nothing: the next command is appended to the same line (`AT+BIRDDMA=1` + LF + `AT+BIRDRUN=1` + CR becomes one bad arm request, answered `BIRDHOUSE DMA arm_rc=-2 capture_queued=0`; nothing is armed or run — asserted). At most 64 characters, printable ASCII only, case-sensitive, no leading or trailing space. Replies end with carriage return + line feed and begin with `BIRDHOUSE `. The board prints nothing on its own in this state: the boot line stopped at the first received line.

Host-measured reply sizes: identity about 1.25 kB; arm 41 bytes; run about 170 bytes; report about 660 bytes; **shutdown observation about 4.2 kB in 36 lines**; longest line 184 characters (limit 383).

## LED sequence

Blips are 80 ms, 240 ms apart, repeated every 2 s (`bf::LedOn`, interposed by `WrapLedOn`).

| When | Pattern |
|---|---|
| Reviewed state | five blips |
| After the arm command | three blips. The five-blip pattern does not return in this boot |
| Run accepted | steady on, through capture, stop, observation, feature extraction and invocation (the main loop does not update the LED while it computes) |
| Run ended, or run refused after the attempt was used | four blips |
| Model locked (invocation failed) | 1 s on, 1 s off. Takes precedence over four blips |
| Transmit failure latched | fast: 100 ms on, 100 ms off |

A refused PDM initialisation goes from three blips straight to four, with no steady phase.

## Timing

| Stage | Bound in code | Expected |
|---|---|---|
| PDM ready wait | 4,000,000 polls or 40,000,000 timer ticks, whichever first | never measured on this board; `ready_polls`, `ready_ticks` report it |
| Capture | 8 s deadline, judged on the board clock | 82 × 64 ms = 5.25 s at the configured rate |
| Stop and observation | 32 samples 16 ms apart; 1,000,000 clock polls at most | 0.51 s |
| Feature extraction | fixed loop counts: 249 frames, each one 512-point single-precision FFT, 40 mel sums and 40 `logf` calls; the processor has a single-precision FPU | **never measured on this board**; `preprocess_us` reports it |
| Invocation | fixed graph | about 1.29 s (the eight self-test invocations took 1,293,750 to 1,293,752 µs) |

From `RUN queued=1 rc=0` to the `COMPUTE` line: about 7.1 s plus feature extraction. The self-test figure is evidence for the invocation only. There is no watchdog; an interrupt storm or a bus stall would leave the board silent with the LED steady.

## Memory

The arena is not touched again (`arena_used` unchanged). PCM, DMA ring and feature buffers are static. The stack high-water mark after the self-test was 1,172 of 8,188 bytes; the capture adds the interrupt path on top of the main loop. The audit's frame inventory (468 bytes for capture inference) is partial and **not a bound**. `stack_peak` in the last identity reply reports what was reached.

The 80,000 samples stay in board RAM while the board is powered. No command clears them; the dump commands would export them.
