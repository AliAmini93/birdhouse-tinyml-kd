# Next owner capture — one real microphone capture from the post-self-test state

2026-12-08. **INACTIVE. Nothing here has been run on hardware, and this document authorises nothing.** Only the owner decides and performs it. It proposes **one** capture of 5 s on the firmware that is already running (build `BHF1-2bd9272eea95ad35`), followed by two read-only queries. It contains no firmware transfer, no reset, no replug, no self-test and no export of audio or features.

Until the owner has reviewed this, the board stays as it is: powered, five blips, no command.

One capture is a **plumbing test**: does the path from the microphone to one model output run once, and what does the shutdown look like. It is not an accuracy trial. `BIRD` and `NON-BIRD` are both neither pass nor fail ([interpretation](RESULT_INTERPRETATION.md)).

This plan is written for the state reported on 2026-12-08 ([contract](POST_SELFTEST_CAPTURE_CONTRACT.md)), not for a fresh boot. If the board has lost power or restarted since, this plan does not apply: stop, report, and do not run the self-test again to "get back" to it. That needs a separate review.

## Preflight gates

Six separate decisions. Each one is the owner's own, recorded with date and time before the next. This document cannot satisfy any of them, and passing one does not pass the next.

### Gate 1 — host security review and protection

The antivirus alert raised earlier on the Windows PC is **unresolved**. This review did not look at the PC and cannot clear it.

- [ ] The alert has been handled under the policy that applies to that PC, and the outcome is recorded by the owner.
- [ ] Real-time protection is **on** and stays on. Nothing here needs it off.
- [ ] No exclusion was added for this work, and none will be.
- [ ] The script that was flagged is not used, in whole or in part, and is not run again.

If any box cannot be ticked honestly, do not start. A new alert at any time during the session ends it (stop table).

### Gate 2 — the serial client

The owner prefers the ordinary interactive Windows PowerShell serial session that carried the test on 2026-12-08. The commands of that session are private and were not available to this review, so the owner confirms each point for the session actually used. No script is given here on purpose.

| Requirement | Why |
|---|---|
| An interactive window, commands typed by hand, one at a time. No script file, no pasted multi-statement block, no chained one-line command, no loop, no timer, no background job | The flagged script was a long one-line program. Every step below needs a human decision anyway |
| No automatic retry, reconnect or port search. The port is identified the ordinary way (Device Manager), not by opening ports in turn | A retry sends a command twice; a reconnect toggles the control lines. The port number changed once before |
| 921600 baud, 8 data bits, no parity, 1 stop bit, no handshake, **DTR on**, RTS off. Never 1200 baud | The bridge forwards nothing while DTR is low. 1200 baud is a control request to the bridge |
| **Receive buffer of at least 16,384 bytes, set before the port is opened** | The shutdown observation is about 4.2 kB sent in one burst. The default receive buffer of the .NET serial port is 4,096 bytes. What does not fit can be lost, and a cut reply is inconclusive |
| **One open, one close.** Opened once in step 1, kept open through step 7, closed once in step 8 | While the port is closed nothing is forwarded and the board does not wait: a report sent then is gone from the session. On 2026-12-08 separate sessions were opened and closed between steps; that is not adequate here |
| Each command is sent as its exact text followed by **one carriage return** (byte `0x0D`) | A line feed alone does not end a command on this board: the text stays in its line buffer and is joined to whatever is sent next. The line-writing call of the .NET serial port ends lines with a line feed unless told otherwise |
| Reading is done by hand and sends nothing. A read that times out does not close or reopen the port | During the capture every received command is executed |
| Everything typed and everything received is kept, with times, in a private record | The raw record is the evidence |
| No other program has the port open. The PC does not sleep, hibernate or restart during the session | A second reader takes bytes. If the PC powers the board, a power state change can restart it |

Not established by this review: whether that session meets every point; how the PC's serial driver behaves under the 4.2 kB burst; whether the applicable policy allows this use. If a point cannot be confirmed, that is the blocker: report it and do not start.

### Gate 3 — risks accepted in writing

- The PDM microphone path and its DMA transfer have **never run on this board** with this firmware line. The guards on it are tested on a PC and audited in the binary, not proven on hardware.
- **There is no watchdog.** An interrupt storm or a bus stall would leave the board silent with the LED steady. The only action left would be removing power, which is not a qualified procedure and loses the state.
- **One attempt.** After the run command, this boot never captures again, whatever happened. There is no retry.
- Arming cannot be undone in this boot, and the five-blip pattern does not return.
- The present state (model up, self-test passed) is lost by any power cycle.
- What the DMA does after the stop can only be **sampled** for 512 ms. Full quiescence cannot be observed.
- The 5 s of audio stay in the board's memory while it remains powered (Gate 5).
- The result says nothing about classification accuracy, sample rate, level or channel.
- Opening the port is a control-line event. On 2026-12-08 opening and closing it did not restart the board; that is one day's observation.

### Gate 4 — the board is still in the reviewed state

Before touching anything:

- [ ] Since the last identity reply on 2026-12-08 the board has had uninterrupted power; no reset button, no replug, no command, and (if the PC powers it) no PC sleep or restart.
- [ ] The red LED shows **five blips every 2 s**.

Anything else — one blip, two, three, four, steady, dark, 1 s on and 1 s off, fast — is a different state. Stop without opening the port.

The second half of this gate is steps 1 and 2.

### Gate 5 — sound, consent and privacy

- [ ] A quiet room, **or** a non-sensitive recording of birds played from a speaker and started before step 4. No one speaks, phones or plays other media within earshot from step 4 until the LED changes.
- [ ] Everyone who could be heard knows that 5 s are captured, and agrees.
- [ ] No other device records the session's sound for this work.

What leaves the board is numbers only: counters, timings, two checksums and seven statistics of the samples (minimum, maximum, mean, RMS, clipped, zeros, longest zero run). No audio and no features are exported; the plan contains no dump command.

The samples themselves remain in board RAM until power is removed, and the firmware has commands that would print them. Choose the sound so that this does not matter.

### Gate 6 — one capture only

- [ ] `AT+BIRDRUN=1` is sent **at most once**. No outcome in this document leads to a second one.

## Steps

**Send** means: the exact text and one carriage return, once. Compare replies character by character. In the expected text, `<n>` is an unsigned number, `<i>` a number that may be negative, `<hex>` hexadecimal digits, and `<A|B>` one of the listed words. Everything else is fixed. If anything differs, go to the stop table before doing anything else.

| Step | Action | Expected |
|---|---|---|
| 0 | Gates 1 to 6 recorded | |
| 1 | Open the port once. Start the record. **Send nothing for 15 s** | **Nothing arrives.** LED five blips |
| 2 | **Send** `AT+BIRDINFO?` | Within 5 s the 14 lines of *identity before*. LED still five blips |
| — | **Owner decision A:** arm. Record it | |
| 3 | **Send** `AT+BIRDDMA=1` | The *arm* line. LED **three blips** |
| — | **Owner decision B, separate from A:** run now. Sound as chosen in Gate 5. Record the time | |
| 4 | **Send** `AT+BIRDRUN=1` | At once the two lines of *run*. LED **steady on** |
| 5 | **Send nothing.** Watch the LED. When it changes, read (reading sends nothing) | After about 7 to 9 s the LED shows **four blips** and the six lines of *report* have arrived |
| — | Check the report against "Before any further command" | |
| 6 | **Send** `AT+BIRDDMA?` | The 36 lines of *shutdown observation* |
| 7 | **Send** `AT+BIRDINFO?` | The 14 lines of *identity after*. LED four blips |
| 8 | Close the record, then close the port once. Leave the board powered. Report | |

In step 1, a line `BIRDHOUSE BOOT build=...` means the board has restarted: the reviewed state is gone.

### Identity before (step 2)

<!-- expected:identity-before -->
```text
BIRDHOUSE INFO BEGIN proto=bf1
BIRDHOUSE INFO build=BHF1-2bd9272eea95ad35 profile=boot-first source_sha256=2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa
BIRDHOUSE INFO model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55
BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=8
BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=1 arena_size=262144 arena_used=147404 invokes=8
BIRDHOUSE INFO samples=80000 rate=16000 block_bytes=4096 blocks=4 cb_blocks=2 settle_blocks=2 thr_q=45
BIRDHOUSE INFO platform=himax-boot-first stack_size=8188 stack_painted=1 stack_peak=<n> heap_size=201456
BIRDHOUSE INFO pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 features_valid=1
BIRDHOUSE INFO guard=model-init kernels=reference stage=READY locked=0 selftest=PASS invokes_ok=8
BIRDHOUSE INFO input=int8[1,40,249,1] in_scale=0.0200184378772974 in_zp=-67 in_index=0 output=int8[1,1] out_scale=0.00390625 out_zp=-128 out_index=42
BIRDHOUSE INFO features=logmel40x249 fft=512 win=400 hop=320 fmin=50 fmax=8000 eps=1e-6 mean=-9.193479537963867 std=3.789201021194458 threshold=0.673462986946106
BIRDHOUSE INFO ops=CONV_2D:3,DEPTHWISE_CONV_2D:3,FULLY_CONNECTED:4,LOGISTIC:2,MEAN:2 nodes=15
BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0 rx_lost=0
BIRDHOUSE INFO END proto=bf1
```

`stack_peak` was 1172 on 2026-12-08; record the value. `features_valid=1` here is the **synthetic** input of the last self-test step, not audio. `seq=0`, `ready=0`, `selftest=NOT_RUN` or any other difference: stop.

### Arm (step 3)

<!-- expected:arm -->
```text
BIRDHOUSE DMA arm_rc=0 capture_queued=0
```

### Run (step 4)

<!-- expected:run -->
```text
BIRDHOUSE PDMINIT status=READY audio_rc=0 open_calls=1 register_calls=1 ready_polls=<n> ready_ticks=<n> ready_word=<hex> errors=0 suppressed_rx=0
BIRDHOUSE RUN queued=1 rc=0
```

Exactly two lines. There is **no** `BIRDHOUSE MODEL` line: the model is already up. A `MODEL` or `MODELDIAG` line here, `queued=0`, or a `BIRDHOUSE GATE refused=` line: stop. From this moment the attempt is used.

### Report (step 5)

<!-- expected:report -->
```text
BIRDHOUSE RESULT seq=9 source=MIC state=DONE decision=<BIRD|NON-BIRD|NONE> out_q=<i> p_x10000=<n> thr_q=45 quality=<CLEAN|CLOCK|SUSPECT>
BIRDHOUSE CAPTURE seq=9 samples=80000 callbacks=41 blocks=82 settle=2 used=79 late=1 inactive=0 per_cb=2..2 fifo=0
BIRDHOUSE TIMING seq=9 intervals=40 min_us=<n> max_us=<n> nominal_us=128000 anomalies=<n> clock_steps=<n> span_us=<n> nominal_span_us=5120000
BIRDHOUSE CHANNELS seq=9 mean_abs_left=<n> mean_abs_right=<n>
BIRDHOUSE PCM seq=9 crc=<hex> min=<i> max=<i> mean=<i> rms=<n> clipped=<n> zeros=<n> zero_run=<n>
BIRDHOUSE COMPUTE seq=9 feature_crc=<hex> capture_us=<n> preprocess_us=<n> invoke_us=<n> arena_used=147404
```

This is the nominal completed run. Deviations that are results, not reasons to stop: `blocks=84 late=3`; other numbers in `CAPTURE` or `TIMING` together with `quality=SUSPECT` or `CLOCK`; `decision=NONE`. A failed run prints `state=FAILED stage=<name> detail=<i> <reason>` in the first line and has **five** lines (no `PCM`), or eight with three `MODELDIAG` lines in front. All of these are classified in the [interpretation](RESULT_INTERPRETATION.md).

**`seq=9` and `source=MIC` on the first line are what make this a capture result.** `state=DONE` and four blips alone do not: a refused run leaves both, with the self-test's old result behind them.

### Before any further command

Steps 6 and 7 are allowed only if **all** of this holds:

- the first report line is `BIRDHOUSE RESULT seq=9 source=MIC state=DONE ...` or `... state=FAILED ...`;
- the last line is `BIRDHOUSE COMPUTE seq=9 ...`;
- six lines for `DONE`; five for `FAILED`; eight if the first three are `MODELDIAG`;
- every line is whole and starts with `BIRDHOUSE `; no `BIRDHOUSE ERROR`, no `BIRDHOUSE BOOT`, no other text;
- the LED shows four blips — or 1 s on, 1 s off, and then only together with `stage=INVOKE`.

Otherwise the state is unknown: send nothing more.

### Shutdown observation (step 6)

<!-- expected:dma -->
```text
BIRDHOUSE DMA armed=1 finished=1 result=<PASS_SAMPLED_ONLY|FAIL|INCONCLUSIVE> window=<n> clock_bad=<n> budget=<n> gap_us=<n> stop_rc=<i> post_enable=<n> during_enable=<n>
BIRDHOUSE DMA enabled=UNOBSERVABLE cpu_irq_pending=UNOBSERVABLE bus_drain=UNOBSERVABLE same_value_writes=UNOBSERVABLE full_quiescence=UNOBSERVABLE
BIRDHOUSE DMA row=0 phase=0 us=0 valid=<n> busy=<n> complete=<n> error=<n> irq=<n> late=<n> enables=<n> changed_words=0
BIRDHOUSE DMA row=1 phase=1 us=0 valid=<n> busy=<n> complete=<n> error=<n> irq=<n> late=<n> enables=<n> changed_words=0
BIRDHOUSE DMA row=<n> phase=2 us=<n> valid=<n> busy=<n> complete=<n> error=<n> irq=<n> late=<n> enables=<n> changed_words=<n>
```

The last form 32 times, `row=2` to `row=33`: 36 lines in all. Count them. Fewer lines means the reply was cut: the DMA class is INCONCLUSIVE; do **not** send the query again under this plan. The class comes from the printed rows and the [rules](RESULT_INTERPRETATION.md#dma-shutdown-observation), not from the `result=` word alone. A capture that never reached the stop prints `finished=0 result=NOT_FINISHED` and no rows.

### Identity after (step 7)

<!-- expected:identity-after -->
```text
BIRDHOUSE INFO BEGIN proto=bf1
BIRDHOUSE INFO build=BHF1-2bd9272eea95ad35 profile=boot-first source_sha256=2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa
BIRDHOUSE INFO model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55
BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=9
BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=1 arena_size=262144 arena_used=147404 invokes=9
BIRDHOUSE INFO samples=80000 rate=16000 block_bytes=4096 blocks=4 cb_blocks=2 settle_blocks=2 thr_q=45
BIRDHOUSE INFO platform=himax-boot-first stack_size=8188 stack_painted=1 stack_peak=<n> heap_size=201456
BIRDHOUSE INFO pdm_faulted=1 detached_callbacks=<n> pcm_valid_samples=80000 features_valid=1
BIRDHOUSE INFO guard=model-init kernels=reference stage=READY locked=0 selftest=PASS invokes_ok=9
BIRDHOUSE INFO input=int8[1,40,249,1] in_scale=0.0200184378772974 in_zp=-67 in_index=0 output=int8[1,1] out_scale=0.00390625 out_zp=-128 out_index=42
BIRDHOUSE INFO features=logmel40x249 fft=512 win=400 hop=320 fmin=50 fmax=8000 eps=1e-6 mean=-9.193479537963867 std=3.789201021194458 threshold=0.673462986946106
BIRDHOUSE INFO ops=CONV_2D:3,DEPTHWISE_CONV_2D:3,FULLY_CONNECTED:4,LOGISTIC:2,MEAN:2 nodes=15
BIRDHOUSE INFO pdm=QUARANTINED pdm_open_calls=1 capture=GATED armed=1 run_attempted=1 rx_lost=0
BIRDHOUSE INFO END proto=bf1
```

This is the reply after a completed run. Against *identity before*: `seq` 8 → 9; `invokes` and `invokes_ok` 8 → 9 (one count, printed twice); `pcm_valid_samples` 0 → 80000; `pdm` → `QUARANTINED` with `pdm_open_calls=1`; `armed=1 run_attempted=1`. `selftest=PASS` is the latch from before the capture, **not a new test**. `detached_callbacks` must equal `late` of `row=33`. After a failed run the reply differs as the [contract](POST_SELFTEST_CAPTURE_CONTRACT.md#stale-data-what-each-outcome-leaves-on-the-board) lists; record it as it is.

## Stop table

**Stop** means: send nothing more. No retry, no second run, no self-test, no dump, no stop command, no reset button, no unplugging, no reopening of the port. Keep the record, leave the board powered, report.

| You see | What it means | Action |
|---|---|---|
| Gate 4: LED not five blips | Not the reviewed state | Stop. Do not open the port |
| Step 1: any byte arrives; a `BIRDHOUSE BOOT` line | The board restarted or is in another state | Stop |
| Step 2: no reply in 5 s | Wrong line ending or settings, or the board does not answer. Nothing was armed | Stop. **Do not send again** |
| Step 2: a line differs, is missing or is extra | Different build or state | Stop. No arm |
| Step 3: anything but the *arm* line (`arm_rc=-1`, `-2`, `-3`, `BIRDHOUSE ERROR busy`) | Already armed, damaged input, or another state | Stop. No run |
| Step 4: `RUN queued=0` with `GATE refused=<reason>` | The gate refused. `pdm_init` (the `PDMINIT status=` word says why) and `model_init` have used the attempt; `identity_required`, `arm_required`, `run_already_used`, `tx_fault` started nothing | Stop. Class `RUN_REFUSED` |
| Step 4: a `MODEL` or `MODELDIAG` line in the reply | The model was not up: not the reviewed state | Stop. Record whatever else arrives; send nothing |
| Any `BIRDHOUSE ERROR` line | Damaged or unexpected input | Stop |
| Step 5: LED goes from three blips to four with no steady phase | The run was refused | Stop |
| Step 5: no complete report 60 s after step 4 | State unknown; a hang is possible | **Keep the port open and the record running.** Send nothing. Wait for review |
| Step 5: report cut, garbled, wrong `seq` or `source`, or LED and report disagree | State unknown | Same |
| LED 1 s on, 1 s off | Model locked by a failed invocation | Steps 6 and 7 only if "Before any further command" holds; else stop |
| LED blinks fast | Transmit failure latched; later output is dropped | Same as unknown state |
| Step 6: fewer than 36 lines | Reply cut | DMA class INCONCLUSIVE. Go on to step 7 only if the lines that came are whole |
| USB disconnect sound, port vanishes, boot lines appear | The board restarted | Stop |
| Antivirus alert at any time | Host security event | Send nothing more. Follow the applicable policy. No bypass, no exclusion, no rerun |
| Smoke, smell or unusual heat | Physical hazard | **Disconnect power at once.** This overrides every rule above, including "leave the board powered" |

The 5 s, 15 s and 60 s are how long to watch before writing down what was seen. They are **not** times after which a reset, a replug or another command becomes safe or allowed.

## How it ends

| Outcome | The board afterwards | Next |
|---|---|---|
| Report complete (`DONE` or `FAILED`), steps 6 and 7 done | Powered. PDM quarantined; this boot cannot capture again. LED four blips, or the lock pattern | Classify. Nothing more is sent. Any new capture needs a new boot, a new review and a new decision |
| Stopped before step 4 | Powered, as it was (three blips if armed) | Report. No capture took place |
| Run refused | Powered. Attempt used or not, as the table says. The stored result is still the self-test's | Report. Do not read it as a capture |
| Unknown state | Powered, untouched, port left open for as long as the session can stay | Report what was seen. Nothing else until a review says what |
| Physical hazard | Power removed | Report |

## What to keep and what to share

Private, never committed: the raw record, screenshots, the port name, any device or host identifier.

To share: which gates were recorded; for each step whether the reply matched; LED at steps 0, 2, 3, 4 and after the report; seconds from step 4 to the LED change; the `PDMINIT`, `RESULT`, `CAPTURE`, `TIMING`, `CHANNELS`, `PCM` and `COMPUTE` lines; the DMA header and rows 0, 1 and 33 plus any row that meets a failure rule; `stack_peak` and `detached_callbacks` of both identity replies; the **capture class** and the **DMA class**, stated separately; anything from the stop table.

## After

Whatever the outcome, this boot is finished for capture. Leave the board powered and send nothing until the result has been reviewed. No second capture, no self-test and no firmware transfer follow from this document.
