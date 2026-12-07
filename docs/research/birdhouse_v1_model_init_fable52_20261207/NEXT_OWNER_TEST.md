# Next owner test — model-init candidate (identity, then one model-only self-test)

2026-12-07. **INACTIVE. Nothing here has been run on hardware, and this document authorises nothing.** Only the owner decides and performs it. It proposes **one** firmware transfer, **one** identity request and, after a separate decision, **one** model-only self-test. It contains **no capture**: no `AT+BIRDDMA=1`, no `AT+BIRDRUN=1`, no PDM, no microphone.

Until the owner has reviewed this, the board stays as it is: powered, four blips, no command, no reset, no replug.

## Gate A — review the one file and its risk

| | |
|---|---|
| Private path (relative to this worktree) | `.local-tools/port-himax/model-init-fable52-20261207-OFFLINE_ONLY/package-c1/out/birdhouse_v1_model_init_OFFLINE_ONLY_do_not_deploy.uf2` |
| Size | **853,504 bytes** (1,667 blocks, family `0xef32c892`) |
| SHA-256 | **`e3359a3f1e111a2716f662af9173bb6ed41e626be9a61176023cae2870298b42`** |
| Build identity the board must report | **`BHF1-2bd9272eea95ad35`** |

What it is and why: [root cause and fix](ROOT_CAUSE_AND_FIX.md), [offline validation](OFFLINE_BUILD_VALIDATION.md).

Accept before copying:

- **No exact rollback is qualified.** A bad write or a bad image can cost the only board. Replacing the installed image gives up an image that is known to start and answer.
- The three first-party kernels have **never run on the ARC core**. Their result on the board is unknown until the self-test prints it.
- Inference time on the board is unknown and the firmware has no watchdog. A self-test that never finishes would leave the board silent; the only remaining action would be removing power, which is not qualified either.
- The earlier antivirus detection on the PC has not been shown to be a false positive. Protection stays **on**. Nothing here needs it off.

Verify size and hash on both machines before touching the board. On Linux: `sha256sum` and `stat -c %s`. On Windows, on an ordinary internal folder (not the board):

```text
Get-FileHash -Algorithm SHA256 -LiteralPath '<folder>\birdhouse_v1_model_init_OFFLINE_ONLY_do_not_deploy.uf2'
(Get-Item -LiteralPath '<folder>\birdhouse_v1_model_init_OFFLINE_ONLY_do_not_deploy.uf2').Length
```

Then, once, and only after you have accepted the above in writing for this exact file: close every serial terminal and WebUSB page; enter the loader with the reviewed BOOT double-click; confirm the single intended `GROVEAI` volume; copy the verified file once with Explorer. No BL702 flash. No automatic retry, factory fallback, reset or second copy. On any mismatch, error or unexpected enumeration, stop and record it.

## Gate B — red LED, then one identity request

Expected LED after the new application starts:

| LED | Meaning |
|---|---|
| Three short blinks, then one long, once | `main()` of this application is running |
| then one blip every 2 s | console running, no identity request answered |
| then two blips every 2 s | identity request answered |
| two quick blinks every second, forever | UART configuration check failed: no serial, no commands |
| fast continuous blinking | a transmit failed: transmitter off until the next boot |
| three or four blips, or steady on | capture states: **must not occur in this test** |

Host session: the plain serial session that returned the identity on 2026-12-07, with real-time protection on. Port as on that day (it was `COM6`), 921600 baud, 8 data bits, no parity, 1 stop bit, no handshake, DTR on, RTS off. A command is its text followed by one carriage return. Type or paste each command by hand, once. Do not use the PowerShell lines of the historical documents, and no script from this repository.

| Step | Do | Continue only if |
|---|---|---|
| B1 | Open the port once, start a log, send nothing for 10 s | Only lines of the form `BIRDHOUSE BOOT build=BHF1-2bd9272eea95ad35 n=<n> pdm=NEVER_INITIALIZED` arrive, about every 2 s; LED one blip |
| B2 | **Send** `AT+BIRDINFO?` | Within 5 s: the 14 lines below, character for character (`<n>` is a number; `stack_peak` below 8188); no boot line after them; LED two blips |

<!-- expected:identity -->
```text
BIRDHOUSE INFO BEGIN proto=bf1
BIRDHOUSE INFO build=BHF1-2bd9272eea95ad35 profile=boot-first source_sha256=2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa
BIRDHOUSE INFO model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55
BIRDHOUSE INFO version=birdhouse-himax-0.1 state=IDLE pending=0 seq=0
BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=0 arena_size=262144 arena_used=0 invokes=0
BIRDHOUSE INFO samples=80000 rate=16000 block_bytes=4096 blocks=4 cb_blocks=2 settle_blocks=2 thr_q=45
BIRDHOUSE INFO platform=himax-boot-first stack_size=8188 stack_painted=1 stack_peak=<n> heap_size=201456
BIRDHOUSE INFO pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 features_valid=0
BIRDHOUSE INFO guard=model-init kernels=reference stage=NOT_RUN locked=0 selftest=NOT_RUN invokes_ok=0
BIRDHOUSE INFO input=int8[1,40,249,1] in_scale=0.0200184378772974 in_zp=-67 in_index=0 output=int8[1,1] out_scale=0.00390625 out_zp=-128 out_index=42
BIRDHOUSE INFO features=logmel40x249 fft=512 win=400 hop=320 fmin=50 fmax=8000 eps=1e-6 mean=-9.193479537963867 std=3.789201021194458 threshold=0.673462986946106
BIRDHOUSE INFO ops=CONV_2D:3,DEPTHWISE_CONV_2D:3,FULLY_CONNECTED:4,LOGISTIC:2,MEAN:2 nodes=15
BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0 rx_lost=0
BIRDHOUSE INFO END proto=bf1
```

The ninth line is new in this profile. `stage=NOT_RUN` and `ready=0 ... invokes=0` show that neither the start nor the identity request touched the model.

**Stop here** unless the self-test has been approved separately. An identity match alone is a complete, reportable result.

## Gate C — one model-only self-test (separate approval)

What the command does and does not do: [model-only validation](MODEL_ONLY_VALIDATION.md). It uses no microphone, no PDM and no DMA, and it does not arm or use the capture gate.

| Step | Do | Continue only if |
|---|---|---|
| C1 | **Send** `AT+BIRDSELFTEST`, then touch nothing and send nothing until the `MODELTEST` line | The 13 lines below in this order, each `<n>` a number, ending in `verdict=PASS`; then LED **five** blips every 2 s |
| C2 | **Send** `AT+BIRDINFO?` | Within 5 s: the second 14 lines below; LED still five blips |
| C3 | Close the log, then close the port. Leave the board powered and report | |

<!-- expected:selftest -->
```text
BIRDHOUSE MODELDIAG stage=READY status=OK locked=0 nodes=15 inits=15 prepares=15 fail_node=-1 fail_op=UNKNOWN fail_opver=-1 fail_status=-1 temp_open=0 reset_refused=0
BIRDHOUSE MODELDIAG arena size=262144 head=<n> tail=<n> free=<n> refused=NONE refused_bytes=0 refused_align=0 refused_free=0 kernels=reference vendor_text=stripped
BIRDHOUSE MODEL status=OK arena_size=262144 arena_used=<n>
BIRDHOUSE SELFTEST model step=1 out_q=-128 expected_q=-128 abs_diff=0 feature_crc=1699e7d0 invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST model step=2 out_q=-125 expected_q=-125 abs_diff=0 feature_crc=a076cc9c invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST model step=3 out_q=-89 expected_q=-89 abs_diff=0 feature_crc=465e5d91 invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST model step=4 out_q=12 expected_q=12 abs_diff=0 feature_crc=40a36a19 invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST model step=5 out_q=100 expected_q=100 abs_diff=0 feature_crc=e467f562 invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST model step=6 out_q=116 expected_q=116 abs_diff=0 feature_crc=e0553cc1 invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST model step=7 out_q=116 expected_q=116 abs_diff=0 feature_crc=7225c21b invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST model step=8 out_q=116 expected_q=116 abs_diff=0 feature_crc=0605df04 invoke_us=<n> verdict=EXACT
BIRDHOUSE SELFTEST summary steps=8 exact=8 close=0 mismatch=0 max_abs_diff=0 verdict=EXACT
BIRDHOUSE MODELTEST verdict=PASS steps=8 max_abs_diff=0 tolerance=0 elapsed_ms=<n> stage=READY locked=0 ready=1 invokes=8 armed=0 run_attempted=0 pdm=NEVER_INITIALIZED pdm_open_calls=0
```

- All eight `out_q` must equal `expected_q`. The tolerance is 0. A `CLOSE` is a failure.
- `head`, `tail`, `free`, `arena_used`, `invoke_us` and `elapsed_ms` are measurements to record, not pass conditions. Cross-check: `head + tail + free = 262144` and `arena_used = head + tail`. On the PC `head` is 140000; the same is expected on the board.
- Timing is **not known**. The first three lines should follow the command quickly; then one step line at a time. While the test runs the LED holds its last state and the board reads no input.

<!-- expected:identity-after -->
```text
BIRDHOUSE INFO BEGIN proto=bf1
BIRDHOUSE INFO build=BHF1-2bd9272eea95ad35 profile=boot-first source_sha256=2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa
BIRDHOUSE INFO model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55
BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=8
BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=1 arena_size=262144 arena_used=<n> invokes=8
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

Against the first reply: `state=DONE seq=8`, `ready=1`, `invokes=8`, `features_valid=1`, `stage=READY ... selftest=PASS invokes_ok=8`. Everything about the PDM and the capture gate is unchanged: `pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0`.

## Stop table

**Stop** means: send nothing more; no retry, no second self-test, no single-step command, no reset button, no unplugging, no second copy. Save the log, leave the board powered, report.

| You see | What it means | Action |
|---|---|---|
| No start signature after the transfer; LED dark, steady, or the old four blips | The image did not take, or did not start | Stop |
| Two quick blinks per second | UART check refused; the application uses no serial | Stop |
| B1: no boot line, another build in it, or other text | Different image, or the transmit path is not working | Stop; send nothing |
| B2: no reply in 5 s; a line differs, is missing or is extra | Different image or state, or damaged transfer | Stop; no self-test |
| Any `BIRDHOUSE ERROR` line | Damaged or unexpected input | Stop |
| `BIRDHOUSE GATE refused=...` after C1 | The gate refused: `identity_required`, `tx_fault` or `model_locked` | Stop |
| `MODELDIAG stage=` anything but `READY`, or `MODEL status=` anything but `OK` | Bring-up failed and says where: [stages](MODEL_ONLY_VALIDATION.md#stages). The model is locked | Record every line; stop. This is the diagnostic result the image was built to give |
| A step line with `CLOSE` or `MISMATCH`; `verdict=LOCKED` | The ARC arithmetic differs, or a kernel failed. The model is locked | Record every line; stop |
| LED 1 s on, 1 s off | Model locked | Stop |
| No new line for 10 minutes after C1 | State unknown; a hang is possible | **Keep the port open and logging.** Send nothing. Wait for review |
| LED blinks fast | Transmit failure latched | Same as unknown state |
| Three or four blips, or steady on | A capture state. Must not happen | Stop; report as a defect |
| USB disconnect sound, port vanishes, boot lines reappear | The board restarted | Stop |
| Antivirus alert at any time | Host security event | Send nothing more; follow the applicable IT policy; do not bypass |
| Smoke, smell or unusual heat | Physical hazard | **Disconnect power at once.** This overrides every rule above |

The 10 minutes are only how long to watch before calling the state unknown. They are not a time after which a reset or unplugging becomes safe.

## What to record

The complete log, kept private. To share: whether each expected line matched; the values of `stack_peak`, `head`, `tail`, `free`, `arena_used`, the eight `invoke_us` and `elapsed_ms`; the LED at each step; anything from the stop table. No audio exists in this test and none is to be produced.

## After a pass

Leave the board powered. **No capture is authorised.** The model is then already up (`ready=1 invokes=8`), which the earlier capture plan did not assume; that plan has to be reviewed again before any capture is considered.
