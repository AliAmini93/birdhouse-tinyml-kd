# Physical boot-first identity milestone — 2026-12-07

**PHYSICAL_BOOT_FIRST_IDENTITY_AND_BIDIRECTIONAL_UART_VERIFIED.** Owner-reported observations and terminal output, not independently witnessed hardware actions. This supplements the frozen offline report at 8a8c7779212b5372fb028d7b6b37504e45218c6a; no historic status is rewritten.

## Gate A and B

- Owner verified the Windows copy of the exact 958464-byte UF2, SHA-256 e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58. Following transfer, reported USB disconnect sound and one short red blink every approximately two seconds. Initial three-short/one-long signature not reported. No target readback.
- On COM6, 921600/8N1, no handshake, DTR=true, RTS=false, the owner reported an exact build boot line (BHF1-1a2f50dce4f6e80a, n=261, pdm=NEVER_INITIALIZED), one 13-byte AT+BIRDINFO? + CR transmission at host elapsed 1603 ms, SENT=1, RX_BYTES=1353 and IDENTITY_MATCH. All required model, configuration and idle-state fields matched the frozen manifest. Owner reported two red blinks every approximately two seconds afterward. Thus the distinct request-dependent response and optical transition establish successful communication in both directions and execution of this full application to its identity handler. The response is reported identity, not independent target model readback or inference.
- Model bytes=59760, model CRC=7ae54f96, expected model SHA-256=9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55. State IDLE, pending=0, seq=0, model ready=0, arena_used=0, invokes=0. PDM=NEVER_INITIALIZED, pdm_open_calls=0, capture=GATED, armed=0, run_attempted=0, rx_lost=0; pdm_faulted=0, detached_callbacks=0, pcm_valid_samples=0, features_valid=0.
- Reported painted stack size 8188 bytes and peak 940 bytes in identity path only (~11.48%). Remaining nominal stack 7248 bytes at that sampled high-water mark, not a measured capture/inference safety margin. Heap size field 201712 is not observed free heap.

## Host-security qualification

The first attempt was blocked by the antivirus before execution with ScriptContainedMaliciousContent; the detection label was Trojan:PowerShell/AmsiBypazz.D!MTB. Owner reported switching off real-time protection and rerunning successfully. This record neither establishes a false positive nor endorses disabling protection. Restoration of real-time protection was requested but not reported. All later tests require enabled protection, approved host tooling, and compliance with local IT policy. Do not circumvent the scanner, add an exclusion, repackage a blocked script to evade detection, or assume host compromise/clearance from the label. If needed, use an approved standard serial terminal with visible commands and validated session settings after resolving security concerns. Raw transcript and binary capture remain private; no host paths, identifiers, audio or raw logs published.

## Decision and limits

Both reviewed physical identity gates met their stated observations. Preserve the currently running image. No additional flash, reset, USB or capture is authorised by this record. Audio capture, model invocation, device inference, PDM interrupt deassertion, stack use under load and DMA quiescence have not been tested on hardware. P1 remains a sampled observation question; P4 offline mitigations are not physical proof. No qualified exact rollback. First capture requires separate owner review and explicit authorisation on this exact build, with a staged plan and protection enabled. A repeated idle identity alone cannot prove absence of a reboot. Observe continuity and qualify this limitation.

This repository is public; do not expand publication of restricted vendor material or private host/device evidence.

[Machine-readable observations](results/physical_identity_20261207.json) | [Historical owner test](NEXT_OWNER_TEST.md) | [Historical PDM decision](PDM_SAFETY_DECISION.md)
