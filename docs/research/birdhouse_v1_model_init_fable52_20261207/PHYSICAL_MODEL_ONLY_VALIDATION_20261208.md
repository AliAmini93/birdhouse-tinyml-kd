# Physical model-only validation — 2026-12-08

**PHYSICAL_MODEL_ONLY_SELFTEST_PASS_OWNER_REPORTED.** The owner-operated Himax Grove Vision AI V1 reported successful model initialization and eight exact INT8 outputs using the reference-kernel recovery candidate. This is the first reported physical validation of this frozen model on this target in this project. Scope is the one model-only sequence, not audio capture or general deployment qualification.

## Provenance and candidate

Offline candidate commit `11b086e3e344947b08c88eb383f850f4345eae2f`; [original owner protocol](NEXT_OWNER_TEST.md) and [fixture contract](MODEL_ONLY_VALIDATION.md) remain unchanged as prospective records. The owner supplied Linux and Windows file checks (853504 bytes, SHA-256 `e3359a3f1e111a2716f662af9173bb6ed41e626be9a61176023cae2870298b42`), explicit acceptance of transfer risk, reported the transfer and LED sequence, provided five matching passive boot messages and the complete 14-line identity before and after the separately approved single self-test. The eight fixture lines, two diagnostics, model status, summary and final verdict were transcribed from the owner-provided PowerShell screenshot. No device action was performed by the documenting assistant. Raw screenshot, logs, serial device identifiers and private binaries are not published.

Build `BHF1-2bd9272eea95ad35`, source SHA-256 `2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa`, model SHA-256 `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55`, model bytes 59760, CRC32 7ae54f96. Both identities matched the planned fixed fields. Initial state IDLE, seq=0, ready=0, invokes=0, stage=NOT_RUN, selftest=NOT_RUN, no PDM initialization. All 15 nodes initialized and prepared successfully; no temporary allocations outstanding, reset refusals or arena request refusal reported.

## Physical fixture results

| Step | Input CRC32 | Expected INT8 | Observed INT8 | Absolute difference | Invoke time (us) |
|---:|---|---:|---:|---:|---:|
| 1 | `1699e7d0` | -128 | -128 | 0 | 1293750 |
| 2 | `a076cc9c` | -125 | -125 | 0 | 1293751 |
| 3 | `465e5d91` | -89 | -89 | 0 | 1293750 |
| 4 | `40a36a19` | 12 | 12 | 0 | 1293750 |
| 5 | `e467f562` | 100 | 100 | 0 | 1293752 |
| 6 | `e0553cc1` | 116 | 116 | 0 | 1293751 |
| 7 | `7225c21b` | 116 | 116 | 0 | 1293750 |
| 8 | `0605df04` | 116 | 116 | 0 | 1293751 |

8/8 EXACT, tolerance 0, no CLOSE or MISMATCH. Firmware-reported elapsed_ms=10408, invoke time range 1293750–1293752 us. These inputs are eight scaled versions of a frozen feature matrix, not eight independent audio recordings. No accuracy or energy conclusion follows.

## Memory and final state

| Measurement | Bytes |
|---|---:|
| Arena total | 262144 |
| Head | 140000 |
| Tail | 7404 |
| Used | 147404 |
| Free | 114740 |
| Stack usable | 8188 |
| Stack peak before self-test | 956 |
| Stack peak after self-test | 1172 |
| Heap size reported | 201456 |

Head + tail = used; used + free = total. Observed stack high-water is not a worst-case bound. Final identity: state DONE, pending 0, seq 8, ready 1, invokes 8, invokes_ok 8, stage READY, locked 0, selftest PASS, features_valid 1 (synthetic), pcm_valid_samples 0, pdm_faulted 0, detached_callbacks 0, pdm NEVER_INITIALIZED, pdm_open_calls 0, capture GATED, armed 0, run_attempted 0, rx_lost 0.

Owner observed one red blip after boot, two after identity and five after successful self-test. Blue WORK LED was steadily on after self-test and reported off after the final identity exchange; its meaning is not established by this observation.

## Deviations and limitations

- Owner disconnected/reconnected USB before the candidate transfer; historical failed boot state not preserved.
- Serial port number changed after transfer; initial open failed, then present port identified. Separate interactive PowerShell receive sessions were opened and closed between steps rather than one continuous terminal log. No repeat self-test or capture was reported.
- Host protection was instructed to remain enabled; actual setting not independently verified. Earlier security alert remains unresolved.

The original failure's exact inner instruction is not physically established. The new image succeeded on the tested board and eight inputs; whole-device readback, repeat boot reliability, watchdog, rollback, MLI performance, end-to-end timing, microphone/PDM/DMA capture, energy and field accuracy remain unqualified. The host timing instrument was not independently calibrated. These are owner-reported physical observations, not independent laboratory replication.

## Next decision

The model-only protocol is complete. Preserve the final observed state; no more board commands or flash/reset/replug are authorized by this report. Review the capture protocol offline for a model already ready, seq=8 and invokes=8, and for the synthetic feature buffer's validity. Any physical capture requires separate owner approval. Do not treat this report as authorization for capture or a second model test.

Machine-readable observations: [physical_model_only_20261208.json](results/physical_model_only_20261208.json).
