# Baseline and physical evidence

2026-12-07. This mission was offline only. No board, serial port, USB device or Windows machine was touched.

## What has been observed on hardware (owner reports)

From the [TX milestone](../birdhouse_v1_uart_recovery_20261205/PHYSICAL_UART_TX_MILESTONE_20261207.md) and its [record](../birdhouse_v1_uart_recovery_20261205/results/physical_uart_tx_20261207.json):

- The installed Boot Probe sent ten exact 15-byte frames `BHBOOT-261205\r\n` to Windows (COM6, 921600 8N1, no handshake, DTR=true, RTS=false), in one receive-only session.
- Recurring red LED pairs had been reported on 2026-12-05.
- That establishes: this probe runs, and data travels Himax UART1 → BL702 → USB CDC → Windows.

Not established: host → Himax receive, loss rate, the original full application's start, the PDM, inference, or anything about this new candidate.

## References

| Item | Value |
|---|---|
| Previous engineering commit | `e9e430d737df7cfe393e2c151d26906a881cd200` (ancestor of this branch) |
| Evidence registration commit | `7d93a094078f8347b4ab9a43c6a2f99887b43ae6` (ancestor of this branch) |
| SDK pin | `9dc2370d4dc269dc4bcafcf0354b8f745d08801f` |
| Toolchain | ARC GNU 10.2.0, existing local copy |
| Original full application ELF (comparison reference) | SHA-256 `3e350b171ed79ae9cdc96d635475b9f6de921288adbc29aab34905d96db41eee` |
| Boot Probe ELF (start-up reference) | SHA-256 `18a844194f2af0c97668c0fb588e8326a1f1cf404a1ab95d3ecdc12740d87bdb` |

## Preserved private artifacts (checked, not modified)

| Image | Bytes | SHA-256 |
|---|---:|---|
| Original full application | 1,260,032 | `0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8` |
| Boot Probe (observed on hardware) | 385,024 | `fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6` |
| Conditional UART-only probe (never deployed, not proposed) | 385,536 | `ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb` |

## Frozen model contract (unchanged)

| Item | Value |
|---|---|
| Model | INT8, 59,760 bytes, SHA-256 `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55` (tracked `.tflite`, C array and the bytes inside the new ELF agree) |
| Input | `[1,40,249,1]`, scale 0.0200184378772974, zero point −67, tensor 0 |
| Output | `[1,1]`, scale 0.00390625, zero point −128, tensor 42 |
| Operators | 15 nodes: CONV_2D v3, DEPTHWISE_CONV_2D v3, FULLY_CONNECTED v4, MEAN v2, LOGISTIC v2 |
| Audio | 16 kHz, 5 s, 80,000 mono samples |
| Features | log-mel 40×249, FFT 512, window 400, hop 320, 50–8000 Hz, eps 1e-6, mean −9.193479537963867, std 3.789201021194458 |
| Threshold | 0.673462986946106 |

No retraining, quantisation or change to feature arithmetic, labels, threshold or inference code. No discrepancy against the frozen artifacts was found.

Host expected values for the on-device model self-test remain in [the 2026-11-11 record](../birdhouse_v1_codex_predeployment_20261111/results/validated/expected_device_values.json).
