# Owner decision for the board with Boot Probe installed

**ZERO_WRITE_TEST_READY · 2026-12-05.** The next physical decision is one receive-only COM6 open with DTR asserted for its lifetime. Keep RTS false, 921600, 8N1, no handshake. The exact v2.0.1 image gates both CDC directions on bit 0 of SET_CONTROL_LINE_STATE and uses a fixed 921600 UART configuration. This changes one line setting relative to the two earlier listeners and collects the raw bytes. The installed probe emits a recognizable frame without a command or reset. [Binary evidence](UART_ROOT_CAUSE_AND_FIX.md)

## First choice · existing image, zero firmware writes

Only the owner can approve and perform this on the separate Windows host. Preconditions are the previously reported normal composite state on COM6, recurring red pairs, a free port, and acceptance of the open/close control-line transition. Watch the red LED *before, throughout and after* the open. Record pair continuity, restart or interruption, USB sounds and timing. Close competing terminals and WebUSB clients. If the state is different, stop. No board action was performed in preparing this plan.

Paste this **one line** into Windows PowerShell. It opens exactly once, sends zero application bytes and disposes the port. DTR transitions on open/close are host control requests. The identified callback selects CDC/attach and the bridge status LED. GPIO27/HX reset belongs to a different decoded path. Physical transitions and Windows delivery remain unmeasured.

```powershell
& { $ErrorActionPreference='Stop'; $p=New-Object System.IO.Ports.SerialPort -ArgumentList @('COM6',921600,'None',8,'One'); $p.Handshake='None'; $p.DtrEnable=$true; $p.RtsEnable=$false; $p.DiscardNull=$false; $p.ParityReplace=0; $p.ReadTimeout=200; $b=New-Object byte[] 4096; $used=0; try { $p.Open(); $sw=[Diagnostics.Stopwatch]::StartNew(); Write-Output 'OPEN COM6'; while ($sw.ElapsedMilliseconds -lt 15000 -and $used -lt 4096) { $n=[Math]::Min($p.BytesToRead,4096-$used); if ($n -gt 0) { $got=$p.Read($b,$used,$n); if ($got -le 0) { throw 'Read made no progress' }; $used+=$got; Write-Output ("RX t_ms={0} n={1}" -f $sw.ElapsedMilliseconds,$got) }; Start-Sleep -Milliseconds 20 }; if ($used -eq 4096) { Write-Output 'CAP' } } catch { Write-Output ("STOP {0}" -f $_.Exception.GetType().Name) } finally { $p.Dispose(); Write-Output ("RX_BYTES={0}" -f $used); if ($used -gt 0) { Write-Output ([BitConverter]::ToString($b,0,$used)) } } }
```

The 15 s window starts after Open returns. Each read is limited to available bytes, remaining capacity and 200 ms. The stopwatch is checked between reads. Windows Open/Dispose and console output have no hard process deadline. Stop with Ctrl+C if the OS stalls or the board changes mode. Save the hex privately. End on deadline, cap, first error or unexpected reset/disconnect. There is no automatic second open, button press, baud change or subsequent write.

| Current Boot Probe observation | Decision |
|---|---|
| Recurring red pairs and exact `BHBOOT-261205\r\n` bytes | Confirms Himax-to-host delivery under the corrected session policy. Hex frame is `42-48-42-4F-4F-54-2D-32-36-31-32-30-35-0D-0A`. Chunks may split a frame. Stop here. The installed probe has no RX handler. |
| A few bytes, fragments or garbling only | Some data reached COM. Check the captured bytes and framing offline. Leave RX, exact image identity and pad timing open. |
| Red pairs continue and RX_BYTES=0 | Main continues. Remaining split is the old submission path, idle sync level, mux/wire or device/host bridge state. The offline candidate below provides the next optical split for a separate decision. |
| Red pairs cease, restart, or USB changes at open/close | Open is associated in time with a state change. Stop and record timing. Do not interpret quiet CDC as a failed write. |
| Open/read error, ambiguous LED, unexpected image or volume | Inconclusive. Stop with the reported exception/count. |

## Conditional engineering candidate · separate decision

Only if the first result leaves a transport question, review **one** full Himax UF2. Separate acceptance must cover the exact file, actual V1 target, one reviewed manual transfer and possible permanent loss of the current installed state/board. There is no qualified exact rollback. Minimum cost for this conditional observation is one additional Himax UF2 transfer, zero BL702 writes, zero manual resets, and one additional separately approved receive-only open to correlate with the optical results. No second UF2 is proposed. [Transfer mechanics](../birdhouse_v1_first_flash_prep_20261113/WINDOWS10_SINGLE_FLASH_OPERATOR_PLAN.md) · [Recovery limits](../birdhouse_v1_windows_uf2_write_audit_20261113/RECOVERY_AND_ROLLBACK_GATES.md)

Private path relative to the project root:

```text
.local-tools/port-himax/uart-recovery-20261205-OFFLINE_ONLY/package/out/birdhouse_v1_uart_probe_OFFLINE_ONLY_do_not_deploy.uf2
```

Verify ordinary host storage on both machines before mode entry. Use `sha256sum` and byte size on Linux. On Windows compare `Get-FileHash -Algorithm SHA256 -LiteralPath <local-file>` and `(Get-Item -LiteralPath <local-file>).Length`. Required **385,536 bytes**, SHA-256 **ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb**. After separate approval, use the reviewed BOOT double-press, identify the single intended GROVEAI volume and copy that verified file once with Explorer. Observe the copy/mode transition and new optical signature. Host hash/copy is not target readback. Stop on mismatch, ambiguous volume, copy error or changed enumeration. An old pair without the new long pulse does not identify this candidate. No fallback flash or BL702 operation follows.

One **long red pulse** (~650 ms, followed by ~450 ms off) marks main and starts each group. Count the following **short** red pulses (~120 ms on, 180 ms off). An extra ~950 ms dark separates groups. The group takes nominally 2.65–3.85 s depending on count. Timer failure can stretch this. Only if the conditional COM open is approved, use the same receive-only line above, with the same DTR setting. Match `BH-UART-261205\r\n` across read boundaries.

| New optical group / raw result | What it establishes |
|---|---|
| No long pulse / old pairs | New entry, transfer, BSP progress or optical visibility unresolved. Stop. |
| Long + 2 short | Native pad selector, sideband setup or UART lookup/ownership/open/format/divisor check failed. The app deliberately skips TX. |
| Long + 3 | Register ownership/format check or readiness failed before the whole frame was stored. A prefix is possible. |
| Long + 4 | All bytes were submitted by individual THR stores. No TEMT indication within the final budget. |
| Long + 5, COM quiet | All marker stores issued and local transmitter-empty sampled afterward. Check the remaining pad/R47, BL RX/routing and CDC path. Electrical transmission is unmeasured. |
| Long + 5, exact marker | New TX path delivered end to end. Preserve this result before considering a command. |
| Long + 6, exact identity reply | The new probe recognized the complete identity line, submitted its reply and saw TEMT. The distinct reply at the host confirms both directions. Code 6 alone confirms only the local observations. |
| Bytes disagree with LED or mode changes | Retain both observations and timestamps. Do not assign those bytes to a particular frame without an exact match. |

Only after visible **new serial marker** success and separate approval, a single identity transaction may use one further COM6 open at the same settings, one binary write of `49 44 3F 0D` (`ID?\r`), and a bounded 15 s raw receive (4096-byte cap), then close. Expected exact reply `BH-ID-261205\r\n`; another periodic marker alone does not establish RX. No audio, AT or capture command is implemented here.

After a confirmed serial path, the application milestone is a boot-first Birdhouse identity before peripheral initialization, then explicit gated PDM capture only. Qualify every vendor auto-start path and P4 boot/error-ISR wait before any new capture decision. Keep the model, threshold, preprocessing and permanent P1 quarantine. Inference remains **NOT_TESTED**.
