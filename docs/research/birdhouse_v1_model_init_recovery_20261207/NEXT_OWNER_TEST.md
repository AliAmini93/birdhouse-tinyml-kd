# Owner decision for BHF1-977aa1737ea7371c

**Current authorization ends at offline review.** Preserve the failed-but-responsive board and its consumed attempt. Leave power, cables and the serial session as observed. The image is a full Himax firmware candidate. There is no qualified rollback procedure and a transfer can permanently lose the board. The earlier antivirus alert remains unresolved. Use only locally approved tools with protection enabled. Retire the earlier capture script.

## 1. Review and verify the private file

The sole preferred candidate is `.local-tools/port-himax/model-init-20261207-OFFLINE_ONLY/package-A/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2` relative to the main Linux checkout. Other builds can have the same basename. Require **965120 bytes** and SHA-256 **`6427ad27747870d574d891db31a8246c4d0990876a43fa125eeda2a61a9a39e5`** both at the Linux source and on the Windows review copy. These commands examine a regular file before any device connection.

```bash
candidate=.local-tools/port-himax/model-init-20261207-OFFLINE_ONLY/package-A/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2
stat -c %s -- "$candidate"
sha256sum -- "$candidate"
```

In an approved PowerShell session, substitute the actual local review file path.

```powershell
$candidate = 'C:\review\birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2'
(Get-Item -LiteralPath $candidate).Length
(Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash
```

## 2. Transfer and verify identity only after owner acceptance

1. Record acceptance of the image, its hash, the possible board loss and the single-transfer limit. Only then use the established manual Himax UF2 transfer once to its known target. No BL702 operation, automatic flash, reset or transfer retry is approved. A missing target, host alert, unexpected reset or transfer error ends this stage. File hashes establish the transferred file's identity. Whole-device readback remains unverified.
2. On the candidate's normal boot, expect three short red blinks then one long blink, then one blip per two seconds. Use one attended, locally approved serial terminal configured before open for 921600, 8N1, no flow control, DTR true, RTS false, ASCII transmit CR, no macros, auto-reconnect or resend. Record output locally. The passive marker is `BIRDHOUSE BOOT build=BHF1-977aa1737ea7371c n=<n> pdm=NEVER_INITIALIZED`. Require the expected build before sending.
3. Send exactly `AT+BIRDINFO?` once with CR. Require the 13 lines below and two red blips per two seconds. The variable stack peak must fit below 8188 bytes. Stop if anything is missing or different. Leave the session idle for the separate model-test decision.

```text
BIRDHOUSE INFO BEGIN proto=bf1
BIRDHOUSE INFO build=BHF1-977aa1737ea7371c profile=model-recovery source_sha256=977aa1737ea7371cdc045db8e30e8e15259c5f7b606d32e8180a0c3ae0304aac
BIRDHOUSE INFO model_sha256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55
BIRDHOUSE INFO version=birdhouse-himax-0.1 state=IDLE pending=0 seq=0
BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=0 arena_size=262144 arena_used=0 invokes=0
BIRDHOUSE INFO samples=80000 rate=16000 block_bytes=4096 blocks=4 cb_blocks=2 settle_blocks=2 thr_q=45
BIRDHOUSE INFO platform=himax-boot-first stack_size=8188 stack_painted=1 stack_peak=<n> heap_size=201456
BIRDHOUSE INFO pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 features_valid=0
BIRDHOUSE INFO input=int8[1,40,249,1] in_scale=0.0200184378772974 in_zp=-67 in_index=0 output=int8[1,1] out_scale=0.00390625 out_zp=-128 out_index=42
BIRDHOUSE INFO features=logmel40x249 fft=512 win=400 hop=320 fmin=50 fmax=8000 eps=1e-6 mean=-9.193479537963867 std=3.789201021194458 threshold=0.673462986946106
BIRDHOUSE INFO ops=CONV_2D:3,DEPTHWISE_CONV_2D:3,FULLY_CONNECTED:4,LOGISTIC:2,MEAN:2 nodes=15
BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0 rx_lost=0
BIRDHOUSE INFO END proto=bf1
```

## 3. Separately accept one model-only sequence

After the owner accepts the verified identity and explicitly authorizes one sequence of **up to eight model invokes**, send only `AT+BIRDSELFTEST` followed by CR, once. Retain the complete stage messages, all fixture lines with timing, and the final summary. The synchronous command can pause LED updates. Two blips should resume afterward. Review CRC, output, tolerance, counters and terminal state against the acceptance table. [Fixture table and expected messages](MODEL_ONLY_VALIDATION.md)

Stop on the first error, unexpected LED/state, protection alert, disconnect, unexplained silence, incomplete output or reset. Keep the last evidence and board state, with no automatic retry or reboot. End the test even on success. No DMA arm or query, run, PCM/feature dump, additional model invocation or capture is authorized. Any later capture decision must account for the ready model, eight recorded invokes and used self-test latch.
