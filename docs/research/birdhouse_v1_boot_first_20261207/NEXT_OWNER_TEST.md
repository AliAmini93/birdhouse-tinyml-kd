# Next owner test — boot-first candidate (identity only)

> **Later status (2026-12-07); the historical text below is unchanged.** The owner reported the [identity test as passed](PHYSICAL_IDENTITY_MILESTONE_20261207.md). Do not run either PowerShell line below. The inactive capture section is superseded by the [first-capture plan](../birdhouse_v1_first_capture_20261207/WINDOWS_OWNER_CAPTURE_PLAN.md), which authorises nothing by itself.

2026-12-07. Nothing here has been run on hardware. Only the owner decides and performs it. This document proposes **one** firmware transfer and **one** identity session. It does **not** authorise a capture.

The installed image is expected to be the Boot Probe observed on 2026-12-07. Replacing it gives up the only image known to run and transmit on this board.

## Gate A — review the one file and its risk

| | |
|---|---|
| Private path (relative to the project root) | `.local-tools/port-himax/boot-first-20261207-OFFLINE_ONLY/package-s1/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2` |
| Size | **958,464 bytes** (1,872 blocks, family `0xef32c892`) |
| SHA-256 | **`e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58`** |
| Build identity the board must report | **`BHF1-1a2f50dce4f6e80a`** |

Accept before copying:

- No exact rollback is qualified. A bad write or a bad image can cost the board. The factory UF2 is another full write through the same unqualified path, not a backup.
- Host-to-board receive, polled transmit and the pin-selector check of this application have never run on hardware (see [implementation](BOOT_FIRST_IMPLEMENTATION.md#what-is-not-proven)). The Boot Probe proves a different transmit method.

Verify size and hash on both machines before touching the board. On Linux: `sha256sum` and `stat -c %s`. On Windows, on an ordinary internal folder (not the board):

```text
Get-FileHash -Algorithm SHA256 -LiteralPath '<folder>\birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2'
(Get-Item -LiteralPath '<folder>\birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2').Length
```

Then, once: close every serial terminal and WebUSB page; enter the loader with the reviewed BOOT double-click; confirm the single intended `GROVEAI` volume; copy the verified file once with Explorer. No BL702 flash. No automatic retry, factory fallback, reset or second copy. On any mismatch, error or unexpected enumeration, stop and record it.

## Gate B — watch the red LED, then one identity session

Expected LED after the new application starts:

| LED | Meaning |
|---|---|
| Three short blinks, then one long (about 2.4 s), once | `main()` of this application is running |
| then one blip every 2 s | console running, no identity request answered |
| then two blips every 2 s | identity request received and answered |
| two quick blinks every second, forever | UART configuration check failed: no serial, no commands, no PDM |
| fast continuous blinking | a transmit failed: transmitter stays off until the next boot |
| three / four blips, or steady on | capture states; **not expected in this test** |

Blink durations are nominal. If TIMER_1 failed to start they differ.

Paste this **one line** into Windows PowerShell. Change only `COM6` if the port number differs. It opens the port once (921600 8N1, no handshake, DTR=true, RTS=false), waits at most 8 s for this build's boot line, then sends exactly 13 bytes once, `41 54 2B 42 49 52 44 49 4E 46 4F 3F 0D` (`AT+BIRDINFO?` + CR). It reads at most 15 s and 8192 bytes. It sends nothing if the expected boot line does not appear.

```powershell
& { $ErrorActionPreference='Stop'; $com='COM6'; $id='BHF1-1a2f50dce4f6e80a'; $p=New-Object System.IO.Ports.SerialPort -ArgumentList @($com,921600,'None',8,'One'); $p.Handshake='None'; $p.DtrEnable=$true; $p.RtsEnable=$false; $p.DiscardNull=$false; $p.ParityReplace=0; $p.ReadTimeout=200; $p.WriteTimeout=1000; $q=[byte[]](0x41,0x54,0x2B,0x42,0x49,0x52,0x44,0x49,0x4E,0x46,0x4F,0x3F,0x0D); $b=New-Object byte[] 8192; $used=0; $sent=0; $t=''; try { $p.Open(); $sw=[Diagnostics.Stopwatch]::StartNew(); Write-Output "OPEN $com"; while ($sw.ElapsedMilliseconds -lt 15000 -and $used -lt 8192) { $n=[Math]::Min($p.BytesToRead,8192-$used); if ($n -gt 0) { $got=$p.Read($b,$used,$n); if ($got -le 0) { throw 'Read made no progress' }; $used+=$got; $t=[Text.Encoding]::ASCII.GetString($b,0,$used) }; if ($sent -eq 0 -and $t -cmatch "BIRDHOUSE BOOT build=$id n=[0-9]+ pdm=NEVER_INITIALIZED`r`n") { $sent=1; $p.Write($q,0,13); Write-Output ("TX_BYTES=13 t_ms={0}" -f $sw.ElapsedMilliseconds) }; if ($sent -eq 0 -and $sw.ElapsedMilliseconds -ge 8000) { Write-Output 'NO_EXPECTED_BOOT_LINE nothing_sent'; break }; if ($sent -eq 1 -and $t.Contains("BIRDHOUSE INFO END proto=bf1`r`n")) { break }; Start-Sleep -Milliseconds 20 } } catch { Write-Output ("STOP {0}" -f $_.Exception.GetType().Name) } finally { $p.Dispose() }; $need=@('BIRDHOUSE INFO BEGIN proto=bf1','BIRDHOUSE INFO build=BHF1-1a2f50dce4f6e80a profile=boot-first source_sha256=1a2f50dce4f6e80a14300346f0c3257e84f18477c2306cd2a20c8d4abb0d28da','BIRDHOUSE INFO model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55','BIRDHOUSE INFO version=birdhouse-himax-0.1 state=IDLE pending=0 seq=0','BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=0 arena_size=262144 arena_used=0 invokes=0','BIRDHOUSE INFO samples=80000 rate=16000 block_bytes=4096 blocks=4 cb_blocks=2 settle_blocks=2 thr_q=45','BIRDHOUSE INFO pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 features_valid=0','BIRDHOUSE INFO input=int8[1,40,249,1] in_scale=0.0200184378772974 in_zp=-67 in_index=0 output=int8[1,1] out_scale=0.00390625 out_zp=-128 out_index=42','BIRDHOUSE INFO features=logmel40x249 fft=512 win=400 hop=320 fmin=50 fmax=8000 eps=1e-6 mean=-9.193479537963867 std=3.789201021194458 threshold=0.673462986946106','BIRDHOUSE INFO ops=CONV_2D:3,DEPTHWISE_CONV_2D:3,FULLY_CONNECTED:4,LOGISTIC:2,MEAN:2 nodes=15','BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0 rx_lost=0','BIRDHOUSE INFO END proto=bf1'); $miss=@($need | Where-Object { -not $t.Contains("$_`r`n") }); if (-not $t.Contains('BIRDHOUSE INFO platform=himax-boot-first ')) { $miss+='BIRDHOUSE INFO platform=himax-boot-first' }; Write-Output ("SENT={0} RX_BYTES={1}" -f $sent,$used); if ($sent -eq 1 -and $miss.Count -eq 0) { Write-Output 'IDENTITY_MATCH' } else { Write-Output 'IDENTITY_NOT_CONFIRMED'; $miss | ForEach-Object { Write-Output "MISSING $_" } }; Write-Output $t; if ($used -gt 0) { Write-Output ([BitConverter]::ToString($b,0,$used)) }; $raw=New-Object byte[] $used; [Array]::Copy($b,$raw,$used); $f=Join-Path $env:USERPROFILE ('birdhouse_identity_{0}.bin' -f (Get-Date -Format 'yyyyMMdd_HHmmss')); [IO.File]::WriteAllBytes($f,$raw); Write-Output ("SAVED_IN_USER_FOLDER={0}" -f (Split-Path $f -Leaf)) }
```

Keep the output and the saved file private. Windows `Open`/`Dispose` have no hard deadline; use Ctrl+C if the OS stalls.

**Pass for this test** is `IDENTITY_MATCH` with `SENT=1`, plus the LED changing from one to two blips. It shows that this build runs, that one command crossed host → bridge → Himax, and that the reply came back, with the PDM never initialised. It shows nothing about the microphone, capture or inference. **Stop there.**

## Failure table

No row permits a retry, a second command, a reset or another write. Record and stop.

| Observation | What it supports |
|---|---|
| No start signature; old red pairs continue | The new image did not take; transfer or loader unresolved |
| No start signature, LED dark or steady | Entry or board start unresolved; possible bad write |
| Two quick blinks per second | Pin selector, sideband or UART open/format/divisor check refused; the application deliberately uses no serial |
| One blip per 2 s, `NO_EXPECTED_BOOT_LINE`, `RX_BYTES=0` | Application loop runs; polled transmit, bridge or host session did not deliver. Nothing was sent |
| `NO_EXPECTED_BOOT_LINE` with other bytes | Different image, garbled line, or the boot line already stopped because a line had reached the board |
| Fast blinking | Transmit failure latched |
| `SENT=1`, no reply, LED stays at one blip | Command did not arrive intact: receive path unverified |
| `SENT=1`, LED shows two blips, reply missing or cut | Command arrived and was answered; return path lost data |
| `BIRDHOUSE ERROR line=invalid`, `line=overlong` or `unknown_command` | Receive path delivers damaged bytes |
| `IDENTITY_NOT_CONFIRMED` with `MISSING` lines | Compare the printed text: a changed field means wrong or faulty image; do not go further |
| `pdm=` not `NEVER_INITIALIZED`, or `armed`/`run_attempted` not 0 | Unexpected state; treat as a defect |
| USB drops, re-enumerates, or the LED restarts at open/close | Port open is associated with a state change; record timing |

## Later, separate decision — one capture (INACTIVE)

**Not authorised by this mission or by Gate A/B.** Consider it only after an `IDENTITY_MATCH` result has been reviewed and the owner approves it in writing for this exact build. Read [the PDM decision](PDM_SAFETY_DECISION.md) first: the bounds are engineering evidence from the binary and host fakes, not hardware results. A hang inside an interrupt cannot be rescued by the main loop. The 30 s window is an observation limit, **not** a point at which reset or power removal becomes safe.

Rules: one capture per boot; commands in this order only; nothing is sent between the run command and the result; no `AT+BIRDSTOP`, no second run, no reset or replug; no PCM or feature dump.

Sequence and required replies:

1. `AT+BIRDINFO?` — this build, `pdm=NEVER_INITIALIZED`, `armed=0 run_attempted=0` (repeated on purpose: it proves the board did not restart since Gate B).
2. `AT+BIRDDMA=1` — `BIRDHOUSE DMA arm_rc=0 capture_queued=0`.
3. `AT+BIRDRUN=1` — `BIRDHOUSE PDMINIT status=READY audio_rc=0 open_calls=1 register_calls=1 ... errors=0`, then `BIRDHOUSE RUN queued=1 rc=0`. LED steady on. About 6–8 s later: `RESULT`, `CAPTURE`, `TIMING`, `CHANNELS`, `PCM` (on success) and `COMPUTE` lines.
4. `AT+BIRDDMA?` — once, only after the `COMPUTE` line. Prints the stored 34-row observation.

The optional pre-capture `AT+BIRDDMA?` of the 2026-11-13 protocol is omitted. The line below implements exactly this and stops at the first unexpected reply.

```powershell
& { $ErrorActionPreference='Stop'; $com='COM6'; $id='BHF1-1a2f50dce4f6e80a'; $p=New-Object System.IO.Ports.SerialPort -ArgumentList @($com,921600,'None',8,'One'); $p.Handshake='None'; $p.DtrEnable=$true; $p.RtsEnable=$false; $p.DiscardNull=$false; $p.ParityReplace=0; $p.ReadTimeout=200; $p.WriteTimeout=1000; $a=[Text.Encoding]::ASCII; $b=New-Object byte[] 65536; $used=0; $t=''; $step=1; $mark=0; $tx=0; $out='NOT_COMPLETED'; try { $p.Open(); $sw=[Diagnostics.Stopwatch]::StartNew(); Write-Output "OPEN $com"; $q=$a.GetBytes("AT+BIRDINFO?`r"); $p.Write($q,0,$q.Length); $tx++; while ($step -ne 0 -and $used -lt 65536) { $n=[Math]::Min($p.BytesToRead,65536-$used); if ($n -gt 0) { $got=$p.Read($b,$used,$n); if ($got -le 0) { throw 'Read made no progress' }; $used+=$got; $t=$a.GetString($b,0,$used) }; $now=$sw.ElapsedMilliseconds; $send=''; if ($step -eq 1) { if ($t.Contains("BIRDHOUSE INFO END proto=bf1`r`n")) { if ($t.Contains("BIRDHOUSE INFO build=$id profile=boot-first ") -and $t.Contains("BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0 rx_lost=0`r`n")) { $send="AT+BIRDDMA=1`r"; $step=2; $mark=$now } else { $out='STOP_IDENTITY_OR_STATE'; $step=0 } } elseif ($now -ge 5000) { $out='STOP_NO_IDENTITY'; $step=0 } } elseif ($step -eq 2) { if ($t.Contains("BIRDHOUSE DMA arm_rc=0 capture_queued=0`r`n")) { $send="AT+BIRDRUN=1`r"; $step=3; $mark=$now } elseif ($t -cmatch "arm_rc=-[0-9]+ capture_queued=0`r`n" -or $now-$mark -ge 3000) { $out='STOP_NOT_ARMED'; $step=0 } } elseif ($step -eq 3) { if ($t -cmatch "BIRDHOUSE COMPUTE seq=1 [^`r`n]*`r`n") { $send="AT+BIRDDMA?`r"; $step=4; $mark=$now; $out='RESULT_RECEIVED' } elseif ($t -cmatch "BIRDHOUSE GATE refused=[a-z_]+`r`n") { $out='STOP_RUN_REFUSED'; $step=0 } elseif ($now-$mark -ge 30000) { $out='NO_RESULT_IN_30S'; $step=0 } } elseif ($step -eq 4) { if ($now-$mark -ge 5000) { $step=0 } }; if ($send -ne '') { $q=$a.GetBytes($send); $p.Write($q,0,$q.Length); $tx++; Write-Output ("TX {0} t_ms={1}" -f $send.Trim(),$now) }; Start-Sleep -Milliseconds 20 } } catch { Write-Output ("STOP {0}" -f $_.Exception.GetType().Name) } finally { $p.Dispose() }; Write-Output ("OUTCOME={0} COMMANDS_SENT={1} RX_BYTES={2}" -f $out,$tx,$used); Write-Output $t; $raw=New-Object byte[] $used; [Array]::Copy($b,$raw,$used); $f=Join-Path $env:USERPROFILE ('birdhouse_capture_{0}.bin' -f (Get-Date -Format 'yyyyMMdd_HHmmss')); [IO.File]::WriteAllBytes($f,$raw); Write-Output ("SAVED_IN_USER_FOLDER={0}" -f (Split-Path $f -Leaf)) }
```

`OUTCOME=RESULT_RECEIVED` only means the sequence completed; read the lines. Record: `state`, `stage`, `quality`, `samples`, `callbacks`, `fifo`, `late`, timing anomalies, `capture_us`, `preprocess_us`, `invoke_us`, the `PDMINIT` counters (`ready_polls`, `ready_ticks`), and the DMA header (`result`, `window`, `clock_bad`, `budget`, `gap_us`, `stop_rc`, `post_enable`, `during_enable`).

The DMA acceptance table of the [2026-11-13 protocol](../birdhouse_v1_pdm_quiescence_diagnostic_20261113/WINDOWS10_SINGLE_CAPTURE_PROTOCOL.md#acceptance-table--evidence-for-this-one-instrumented-execution) applies unchanged; a growing `late` count is still a FAIL, although the new guard swallows that completion (see the last table below). `PASS_SAMPLED_ONLY` is not proof that the P1 race is closed. `INCONCLUSIVE` with `budget=1` is possible, because the real duration of one poll on this board has never been measured; do not retry. Neither result closes P4 as a physical fact.

| Outcome | Stop disposition |
|---|---|
| `STOP_IDENTITY_OR_STATE`, `STOP_NO_IDENTITY` | Board restarted, differs, or receive failed. No arm, no run |
| `STOP_NOT_ARMED` | No run |
| `STOP_RUN_REFUSED` with `refused=pdm_init` | PDM initialisation failed in a bounded way; `PDMINIT status=` says how. The one attempt of this boot is used |
| `NO_RESULT_IN_30S` | State unknown; a hang is possible. No further command; owner decides about the board |
| `RESULT ... state=FAILED` | Record stage and detail. No inference was produced. No retry |

## Differences from the earlier operator contract

| Earlier full application | This candidate |
|---|---|
| Vendor AT server with echo and prompt | Own dispatcher: no echo, no prompt; line ends with CR, LF ignored, 64 characters at most |
| Vendor AT commands also available | Only `BIRD*` commands exist |
| `BIRDRUN` / `BIRDRUN=1`; the runtime refused other counts | same commands; other counts answer `ERROR bad run count`; one accepted attempt per boot, even one that fails before the PDM starts |
| No gate | identity → `BIRDDMA=1` → `BIRDRUN=1`; refusals print `BIRDHOUSE GATE refused=...` with `rc` −3 identity, −4 arm, −1 used, −7 transmit fault, −6 model, −5 PDM |
| `BIRDDMA=1` any time before a run | refused with `arm_rc=-3` before an identity reply |
| PDM initialised at boot | initialised inside the accepted run only |
| — | new `BIRDPDM?` (read-only PDM initialisation report) |
| A late DMA completion entered the vendor callback, which re-armed DMA: seen as `late` and `post_enable=1` | The completion is swallowed before the vendor callback: seen as `late` only. `post_enable=1` would now mean an enable from some other path |
