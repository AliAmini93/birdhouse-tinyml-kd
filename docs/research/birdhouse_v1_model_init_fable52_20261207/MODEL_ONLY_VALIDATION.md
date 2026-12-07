# Model-only validation

2026-12-07. This describes the one command that validates the model on the board without any audio, and what the PC tests show about it. **Nothing here has run on the board.**

## The command

```text
AT+BIRDSELFTEST
```

It is the self-test command the firmware already had. The console and the runtime routine behind it are unchanged. In this profile the call passes a gate first, and the model wrapper behind it is the [guarded one](ROOT_CAUSE_AND_FIX.md#guard-mi_modelcc).

What it does, in the main loop, in this order:

1. Refuses unless the identity request has been answered in this boot, the transmitter has no fault, and the model is not locked.
2. On first use, brings the model up and prints the two diagnostic lines and the status line.
3. Runs eight inferences on frozen synthetic inputs and prints one line per step, then a summary.
4. Prints one verdict line.

What it does not do: no microphone, no PDM, no DMA, no audio library call, no capture, no PCM or feature dump. It does not arm the capture gate and does not use the capture attempt.

### Inputs and expected outputs

Step *k* (1 to 8) uses the embedded reference feature matrix scaled by *k*/8 about the input zero point (−67), truncated toward zero. The expected raw outputs were generated with TensorFlow 2.15.1 reference kernels and are compiled in (`bh_selftest_expected.h`, unchanged).

| Step | Input CRC-32 | Expected `out_q` |
|---|---|---|
| 1 | `1699e7d0` | −128 |
| 2 | `a076cc9c` | −125 |
| 3 | `465e5d91` | −89 |
| 4 | `40a36a19` | 12 |
| 5 | `e467f562` | 100 |
| 6 | `e0553cc1` | 116 |
| 7 | `7225c21b` | 116 |
| 8 | `0605df04` | 116 |

**Pass means all eight exact.** The tolerance is 0 (`kSelfTestTolerance`). The step lines keep the earlier wording, where a difference of 1 or 2 is called `CLOSE`; in this profile `CLOSE` is **not** a pass and locks the model. The decision threshold (quantised 45) is not involved and is unchanged.

### Verdict line

```text
BIRDHOUSE MODELTEST verdict=<PASS|LOCKED|NOT_RUN|STEP_OK> steps=<n> max_abs_diff=<n> tolerance=0 elapsed_ms=<n> stage=<stage> locked=<0|1> ready=<0|1> invokes=<n> armed=<0|1> run_attempted=<0|1> pdm=<state> pdm_open_calls=<n>
```

| Verdict | Meaning | Model afterwards |
|---|---|---|
| `PASS` | Bring-up succeeded and all eight outputs are exact | ready |
| `LOCKED` with `stage=SELFTEST` | An output differed; the extra line gives `abs_diff` | locked |
| `LOCKED` with `stage=INVOKE` | A kernel reported an error during inference; the extra line gives node and operator | locked |
| `LOCKED` with any other stage | Bring-up failed at that stage | locked |
| `NOT_RUN` | The runtime did not run it (step number out of range, or the runtime is busy) | unchanged |
| `STEP_OK` | Single-step form only (`AT+BIRDSELFTEST=k`); never the pass verdict | ready |

Nothing reports success after a failed `AllocateTensors` or `Invoke`, and no ready flag survives a failure.

### Stages

`stage=` in the diagnostic and verdict lines:

| Stage | Meaning |
|---|---|
| `NOT_RUN` | No bring-up yet in this boot |
| `ARGUMENTS`, `FLATBUFFER`, `SCHEMA` | Model pointer, file identifier or schema version wrong |
| `OPERATORS` | An operator or version outside the frozen five; `fail_node`, `fail_op`, `fail_opver` name it |
| `ARENA` | Arena below the guard's minimum; the SDK was not started |
| `START` | The interpreter failed before any kernel was initialised |
| `NODE_INIT` | A kernel returned no operator data from `Init` |
| `PREPARE` | A kernel's `Prepare` returned an error; `fail_status` is its value |
| `TEMP_LEAK` | A kernel returned from `Prepare` with temporaries allocated: the defect that failed the installed build; `temp_open` counts them |
| `ARENA_REQUEST` | The arena refused a request and the SDK carried on; `refused*` describe the first one |
| `PLAN` | All nodes prepared; the memory plan failed |
| `TENSORS` | Input or output tensor does not match the frozen contract |
| `READY` | Bring-up succeeded |
| `INVOKE` | A kernel failed during inference |
| `SELFTEST` | An output differed from its expected value |

### State afterwards

After a pass:

| Field | Value | Note |
|---|---|---|
| `ready` | 1 | brought up once; later uses do not repeat it |
| `invokes`, `seq` | 8, 8 | real counts, not reset |
| `state` | `DONE` | the last reference result, as `AT+BIRDLAST?` would print it |
| `features_valid` | 1 | the buffer holds the synthetic input of step 8 |
| `armed`, `run_attempted` | 0, 0 | the capture gate is untouched |
| `pdm`, `pdm_open_calls` | `NEVER_INITIALIZED`, 0 | |
| Identity extra line | `stage=READY locked=0 selftest=PASS invokes_ok=8` | |

The capture path is the same as before: it would still need the arm command and the run command, it would still be used once, and it would find the model already up. **This document authorises no capture.** A capture on an image with `invokes=8` is a separate decision.

After a lock: the model stays unusable until the next boot. A run command would be refused as on the installed build (`rc=-6`, `GATE refused=model_init`) with the attempt used. A repeated self-test prints `GATE refused=model_locked` and the stored diagnostic lines again; it does not retry.

### Red LED

| LED | Meaning |
|---|---|
| Five blips every 2 s | self-test passed in this boot (shown while no capture state applies) |
| 1 s on, 1 s off | model locked |
| One or two blips every 2 s | idle, or identity answered, as on the installed build |
| Fast blinking; steady on | transmit fault; capture active. Both keep priority |

While the eight inferences run the main loop is busy: the LED holds whatever it showed and no command is read.

## PC evidence

All through the unchanged console, with fakes for the UART, the timer and the PDM, on both kernel selections (PC selection and the board's selection with a mock of the MLI library, where the first-party kernels must make no MLI call):

| Case | Result |
|---|---|
| Before the identity request | `GATE refused=identity_required`; nothing started |
| Identity | One more line inside the frame; no bring-up, no PDM call |
| Self-test, good model | Two diagnostic lines, `MODEL status=OK`, eight `EXACT`, `verdict=PASS`, five blips; zero PDM calls; zero MLI calls |
| Identity and `AT+BIRDLAST?` after a pass | `selftest=PASS invokes_ok=8`; `seq=8 state=DONE out_q=116` |
| Second self-test | Runs again, `invokes=16`, no second bring-up |
| Capture path after a pass | Arm and run behave as before; PDM initialised once, after the model |
| Capture as first model use | `MODELDIAG` before any PDM call |
| Bring-up fails on the capture path (leak injected at node 1) | `stage=TEMP_LEAK fail_node=1`, `rc=-6`, `refused=model_init`, no PDM call, attempt used, locked LED |
| Bring-up fails in the self-test (`Prepare` error at node 3; arena 8,192 bytes) | `stage=PREPARE` with node, operator, status; `stage=ARENA`; `verdict=LOCKED`; capture refused |
| Kernel error during inference (node 6) | `stage=INVOKE fail_node=6 fail_op=CONV_2D`, locked |
| Output off by one count | Eight `CLOSE`, `stage=SELFTEST abs_diff=1`, `verdict=LOCKED`, capture refused |
| Single step | `STEP_OK`, never `PASS`; a wrong step locks with its number |
| Transmit fault | Nothing new starts; the fault pattern stays |
| Line length | Longest line 190 characters; the transport holds 383 |

171 checks pass on each kernel selection. The guard itself (leak at any operator, operand type and rank mutations, missing bias, `Init` without data, injected refusals, the arena-size sweep, 28 reference vectors) has 456 and 428 checks: [offline validation](OFFLINE_BUILD_VALIDATION.md#pc-tests).

On the binary: the self-test reaches 233 functions and the kernels with all of TFLite Micro reach 470; none is an audio, PDM or DMA function. Neither the capture path nor any interrupt handler reaches a function of the profile. The four interposed calls are entered from the reviewed places only.

## What only the board can show

- That the ARC-compiled kernels give the eight exact outputs. **ARC inference is not verified offline.**
- Time per step (`invoke_us`) and for the whole test (`elapsed_ms`). Unknown; the arithmetic count suggests seconds per step. There is no watchdog.
- Arena use on a 32-bit target (`head`, `tail`, `free`, `arena_used`). The tensor area is expected to be 140,000 bytes as on the PC; the tail is expected to be smaller than the PC's 8,736.
- Stack use, read from `stack_peak` in the identity reply after the test.

One inherited detail: after a refused or failed single step the console also prints `BIRDHOUSE ERROR self-test step must be 1..8 and no capture active`. The text is misleading in that case. The owner plan does not use the single-step form.
