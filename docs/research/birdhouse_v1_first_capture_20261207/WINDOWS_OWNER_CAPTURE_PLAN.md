# Windows owner plan: one capture on build `BHF1-1a2f50dce4f6e80a`

2026-12-07. **INACTIVE. Nothing here has been run, and this document authorises nothing.** Only the owner may perform it, after every box in part 1 is true.

Do **not** use the PowerShell lines of the [historical owner test](../birdhouse_v1_boot_first_20261207/NEXT_OWNER_TEST.md). This plan uses a standard terminal and manual steps. No script is needed.

## 1. Before connecting: all must be true

- [ ] Windows real-time protection is **on** and stays on.
- [ ] The earlier detection (`Trojan:PowerShell/AmsiBypazz.D!MTB`) has been reviewed under the IT policy that applies to this PC, and the outcome is written down. A false positive has not been established. No exclusion, no restore, no rerun of that script. Without an IT contact, at least review Protection history, update definitions, run a full scan and record the result. Anything unresolved: do not proceed.
- [ ] An approved Tera Term 5.7.1 is set up and checked as in [appendix A](#appendix-a-terminal-setup).
- [ ] You have read the [residual risks](BASELINE_AND_READINESS.md#residual-risks) and written the authorisation below.
- [ ] No other program or web page uses the board. Nothing is plugged into its Grove (I2C) connector. The PC will not sleep.
- [ ] The board has not been reset or unplugged since the identity test, or you know why it lost power and the authorisation says so.
- [ ] Sound chosen: a quiet room, or a looping non-sensitive recording of birds. Nobody speaks near the board.
- [ ] Red LED: **two** short blinks every 2 s. (After a known power loss: one blink.)

Authorisation, written by you before step 1:

> I authorise one capture attempt on the installed build BHF1-1a2f50dce4f6e80a with this plan. I accept that it may hang or damage my only board, that no exact rollback is qualified, and that there is no retry. Protection is on; detection review outcome: ____. Board power since the identity test: continuous / removed because ____ (a fresh boot is accepted).

If you do not accept the risk or the security review is not done, **stop here**. The identity result remains valid.

## 2. Session: one connection, each command once

The board has no timeout between steps 1 to 4. Compare replies as slowly as you like. A reply is expected within 5 s, except the report of step 4.

| Step | Do | Continue only if |
|---|---|---|
| 1 | Connect once, start the log, **send nothing**, wait 10 s | No text arrives; LED unchanged. (Known power loss: only boot lines of this build, [B0](#appendix-b-expected-replies)) |
| 2 | **Send** `AT+BIRDINFO?` | All 13 lines of B1, character for character; only `stack_peak` may differ and must stay below 8188; no other new line |
| 3 | Start the recording if used. **Send** `AT+BIRDDMA=1` | Exactly B2; LED **three** blinks |
| 4 | **Point of no return.** **Send** `AT+BIRDRUN=1`, start a 30 s clock, touch nothing | B3 within about 2 s, LED steady; then report B4 ending in a `COMPUTE` line; LED **four** blinks |
| 5 | Only after the `COMPUTE` line **and** four blinks: **Send** `AT+BIRDDMA?` | B5: header, notice, rows 0 to 33 |
| 6 | Optional. Only if B4 says `state=DONE` and B5 does not say `result=FAIL`: **Send** `AT+BIRDINFO?` | B6 |
| 7 | Close the log, then disconnect. Leave the board powered and report | |

A `COMPUTE` line ends a report. It does **not** mean success: failed runs print it too. Judge the run with [result interpretation](RESULT_INTERPRETATION.md).

## 3. Stop table

**Stop** means: send nothing more; no retry, no `AT+BIRDSTOP`, no second capture, no reset button, no unplugging, no reflash. Save the log, leave the board powered, report. After saving the log you may disconnect the terminal, **except** in the unknown state below.

| You see | What it means | Action |
|---|---|---|
| Before connecting: LED not as in part 1 | Restarted, already armed or used, or faulted | Do not connect; stop |
| Step 1: `BIRDHOUSE BOOT` lines without a known power loss | The board restarted | Stop |
| Port missing or open fails; USB disconnect sound; unexpected text | Host or board state changed | Stop |
| Step 2: no reply in 5 s | Control line, receive path or application not working | Stop |
| Any `BIRDHOUSE ERROR` line | Damaged or unexpected input | Stop |
| Step 2: a line differs, is missing or is extra | Different image or state | Stop; do not arm |
| Step 3: anything but B2 | Not armed | Stop; do not run |
| `BIRDHOUSE RUN queued=0` with `GATE refused=...` | No capture | Stop |
| Complete report with `state=FAILED`, four blinks | Failed in a reported way | Step 5 once, then step 7 |
| No complete report 30 s after step 4, whatever the LED shows | State unknown; a hang is possible | **Keep the terminal connected and logging.** Wait for review. Later text: record it, send nothing |
| LED blinks fast | Transmit failure latched | Same as unknown state |
| Report complete but LED not at four blinks | Main loop state unclear | No step 5; same as unknown state |
| Step 5 or 6: reply missing or cut after 5 s | Report path or board state unclear | Stop; same as unknown state |
| B5 says `result=FAIL` | DMA activity seen after stop | No step 6; step 7; report as a safety finding |
| Antivirus alert at any time | Host security event | Send nothing more; follow IT policy |
| Smoke, smell or unusual heat | Physical hazard | **Disconnect power at once.** This overrides every rule above |

The 30 s is only how long you watch before calling the state unknown. It is not a time after which reset or unplugging becomes safe.

Keep the log private. Share only the values listed in [what to record](RESULT_INTERPRETATION.md#what-to-record). No audio or feature dump.

## Appendix A: terminal setup

Settings below were checked against the official Tera Term [manual](https://teratermproject.github.io/manual/5/en/) and [v5.7.1 source](https://github.com/TeraTermProject/teraterm/tree/v5.7.1). **They have not been tried on your PC.** Obtain the program only through an approved channel. Another version or client is not covered: stop and ask.

1. Start Tera Term, press **Cancel** in the New connection window. *Setup → Save setup*, to a new private file, for example `birdhouse-capture.ini`. Close Tera Term.
2. In that file, under `[Tera Term]`, set:

```ini
ComPort=6
BaudRate=921600
DataBit=8
Parity=none
StopBit=1
FlowCtrl=none
FlowCtrlDTR=1
FlowCtrlRTS=0
AutoComPortReconnect=off
CRSend=CR
LocalEcho=off
DisablePasteMouseRButton=on
DisablePasteMouseMButton=on
DisableAcceleratorSendBreak=on
DisableMenuSendBreak=on
StartupMacro=
```

   `ComPort` is the number shown for the board in Device Manager (6 in earlier sessions). Two defaults are wrong for this test: `FlowCtrlRTS=1` (RTS high) and `AutoComPortReconnect=on`. Never use 1200 baud: the bridge treats it as a control request.
3. Start `ttermpro.exe /F="<full path of that file>"`, press **Cancel**, and check *Setup → Serial port*: 921600, 8 bit, no parity, 1 stop bit, flow control none, **DTR Enable**, **RTS Disable**. Check *Setup → Terminal*: transmit new-line CR, local echo off. If it connects by itself, close it and stop.
4. Connect: *File → New connection → Serial*, the port, OK.
5. At once: *File → Log*, new file, **Text**, **Plain text**, a timestamp, **Include screen buffer**.
6. To send: *Control → Broadcast command*. **Realtime mode off**, **Enter key = CR** (the board acts on CR), **Send to this process only**. Type one command, read it, press Submit once, then empty the box. Keep only one Tera Term window open. Do not type or click-paste into the terminal window.

DTR is confirmed indirectly: the [analysed v2.0.1 bridge image](../birdhouse_v1_uart_recovery_20261205/UART_ROOT_CAUSE_AND_FIX.md) forwards nothing while DTR is low, so a reply in step 2 shows it was set. RTS cannot be observed independently; that image does not use it for data.

## Appendix B: expected replies

`<n>` is a number, `<hex>` hexadecimal, `a|b` one of the choices. Lines end with CR LF.

**B0** (only after a known power loss; repeats every 2 s until step 2):

```text
BIRDHOUSE BOOT build=BHF1-1a2f50dce4f6e80a n=<n> pdm=NEVER_INITIALIZED
```

**B1** (13 lines):

```text
BIRDHOUSE INFO BEGIN proto=bf1
BIRDHOUSE INFO build=BHF1-1a2f50dce4f6e80a profile=boot-first source_sha256=1a2f50dce4f6e80a14300346f0c3257e84f18477c2306cd2a20c8d4abb0d28da
BIRDHOUSE INFO model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55
BIRDHOUSE INFO version=birdhouse-himax-0.1 state=IDLE pending=0 seq=0
BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=0 arena_size=262144 arena_used=0 invokes=0
BIRDHOUSE INFO samples=80000 rate=16000 block_bytes=4096 blocks=4 cb_blocks=2 settle_blocks=2 thr_q=45
BIRDHOUSE INFO platform=himax-boot-first stack_size=8188 stack_painted=1 stack_peak=<n> heap_size=201712
BIRDHOUSE INFO pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 features_valid=0
BIRDHOUSE INFO input=int8[1,40,249,1] in_scale=0.0200184378772974 in_zp=-67 in_index=0 output=int8[1,1] out_scale=0.00390625 out_zp=-128 out_index=42
BIRDHOUSE INFO features=logmel40x249 fft=512 win=400 hop=320 fmin=50 fmax=8000 eps=1e-6 mean=-9.193479537963867 std=3.789201021194458 threshold=0.673462986946106
BIRDHOUSE INFO ops=CONV_2D:3,DEPTHWISE_CONV_2D:3,FULLY_CONNECTED:4,LOGISTIC:2,MEAN:2 nodes=15
BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0 rx_lost=0
BIRDHOUSE INFO END proto=bf1
```

**B2**:

```text
BIRDHOUSE DMA arm_rc=0 capture_queued=0
```

**B3**:

```text
BIRDHOUSE MODEL status=OK arena_size=262144 arena_used=<n>
BIRDHOUSE PDMINIT status=READY audio_rc=0 open_calls=1 register_calls=1 ready_polls=<n> ready_ticks=<n> ready_word=<hex> errors=0 suppressed_rx=0
BIRDHOUSE RUN queued=1 rc=0
```

**B4**, successful run (a successful one cannot arrive before about 5 s):

```text
BIRDHOUSE RESULT seq=1 source=MIC state=DONE decision=BIRD|NON-BIRD|NONE out_q=<n> p_x10000=<n> thr_q=45 quality=CLEAN|CLOCK|SUSPECT
BIRDHOUSE CAPTURE seq=1 samples=80000 callbacks=<n> blocks=<n> settle=2 used=<n> late=<n> inactive=0 per_cb=<n>..<n> fifo=0
BIRDHOUSE TIMING seq=1 intervals=<n> min_us=<n> max_us=<n> nominal_us=128000 anomalies=<n> clock_steps=<n> span_us=<n> nominal_span_us=<n>
BIRDHOUSE CHANNELS seq=1 mean_abs_left=<n> mean_abs_right=<n>
BIRDHOUSE PCM seq=1 crc=<hex> min=<n> max=<n> mean=<n> rms=<n> clipped=<n> zeros=<n> zero_run=<n>
BIRDHOUSE COMPUTE seq=1 feature_crc=<hex> capture_us=<n> preprocess_us=<n> invoke_us=<n> arena_used=<n>
```

A failed run starts with this instead, has no `PCM` line, and may arrive at once:

```text
BIRDHOUSE RESULT seq=1 source=MIC state=FAILED stage=<name> detail=<n> <name>
```

**B5** (header, notice, then 34 rows):

```text
BIRDHOUSE DMA armed=1 finished=<n> result=PASS_SAMPLED_ONLY|FAIL|INCONCLUSIVE|NOT_FINISHED window=<n> clock_bad=<n> budget=<n> gap_us=<n> stop_rc=<n> post_enable=<n> during_enable=<n>
BIRDHOUSE DMA enabled=UNOBSERVABLE cpu_irq_pending=UNOBSERVABLE bus_drain=UNOBSERVABLE same_value_writes=UNOBSERVABLE full_quiescence=UNOBSERVABLE
BIRDHOUSE DMA row=<n> phase=<n> us=<n> valid=<n> busy=<n> complete=<n> error=<n> irq=<n> late=<n> enables=<n> changed_words=<n>
```

Row 0 is taken **before** the stop, so `busy=1` there is normal. Fewer than 34 rows is possible and makes the observation inconclusive at best.

**B6**: as B1, except these four lines and `stack_peak`. `QUARANTINED` and `pdm_faulted=1` are **expected** after any capture.

```text
BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=1
BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=1 arena_size=262144 arena_used=<n> invokes=1
BIRDHOUSE INFO pdm_faulted=1 detached_callbacks=<n> pcm_valid_samples=80000 features_valid=1
BIRDHOUSE INFO pdm=QUARANTINED pdm_open_calls=1 capture=GATED armed=1 run_attempted=1 rx_lost=<n>
```
