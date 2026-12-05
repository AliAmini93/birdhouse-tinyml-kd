# Birdhouse V1 first physical transfer

2026-12-05 | `HOST_TRANSFER_OBSERVED / USB_CDC_PRESENT / AT_RESPONSE_EMPTY / HIMAX_BOOT_UNKNOWN / INFERENCE_NOT_TESTED`

The owner supplied the physical observations below. Codex inspected local files and public sources offline. This record supplies no new hardware authorizations.

| Order | Owner observation | Limit |
|---|---|---|
| Before copy | On Windows 10, BOOT double-click exposed FAT GROVEAI as G:, 33,423,360 bytes. INFO_UF2 reported TinyUF2 `2d5b48b`, Aug 23 2022, SDK `V1.4.3-8-g8742503a`, model/board Grove AI. | INFO_UF2 identifies a reported bridge build. The volume size is the synthetic FAT volume size. |
| Copy | Owner independently verified the same file on Ubuntu and Windows, then used Explorer to copy exactly one complete UF2. The middle LED blinked, Explorer completed, Windows played the USB disconnect sound and GROVEAI disappeared. | Matches the documented copy/mode transition. No target readback, verify receipt or boot marker was recorded. |
| After copy | Windows enumerated composite VID `2886`, PID `8060`, Vision AI MI_02 and CDC MI_00 (COM6), all reported OK. | This establishes post-copy BL702 USB enumeration. Himax reset, flash state and application identity are unknown. |
| First console attempt | Multiline PowerShell paste arrived in reversed order and left a continuation prompt. The owner canceled. | No successful open from this attempt was established. |
| Completed console attempt | .NET SerialPort opened COM6 at 921600, 8N1, no flow control, DTR/RTS false, write timeout 2 s. After 500 ms it wrote one CR-terminated `AT+BIRDINFO?`, waited 10 s, called `ReadExisting()` and closed in finally. Host printed OPENED and COMMAND SENT, empty RESPONSE, END. No exception. | Host acceptance of the write does not establish UART arrival. ReadExisting was a text snapshot long after startup. Raw bytes, control lines, boot timing and Himax progress were unmeasured. |

There is no reported later flash, erase, recovery, intentional BL702 update or microphone run. The November predeployment decision preceded this physical observation. Its [publication receipt](../birdhouse_v1_deployment_decision_20261114/SYNC_RECEIPT.md) identifies source commit `0030d091c81331941ed1c967e9c36abd063872de` independently of the research base `44cc75b98c5b7f2cdc90fececb550a4566bef493`. The current branch was initially clean at `ca525fb`. The SDK checkout was clean at `9dc2370d4dc269dc4bcafcf0354b8f745d08801f`.

All 98 entries in the preserved source inventory rehashed against the deployed commit. The current mission updates the Himax README, build wrapper, packager and focused tests and adds the separate boot-probe sources. The archived inventory and the deployed Birdhouse application remain available at their recorded identities.

## Original artifact identities verified locally

| Original file | Bytes | SHA-256 |
|---|---:|---|
| Deployed-source UF2, 2,461 blocks, family `0xef32c892` | 1,260,032 | `0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8` |
| Exact linked ELF | 1,667,964 | `3e350b171ed79ae9cdc96d635475b9f6de921288adbc29aab34905d96db41eee` |
| Packaged image | 629,808 | `abb9a98da36447c9632d14d8b913a21480aedd8c9afbc594ffc8b91d1159fe1b` |
| Frozen TFLite model and reconstructed packaged bytes | 59,760 | `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55` |

The verifier reconstructed the model even across split SBS descriptors. The model contract remains mono 16 kHz, 80,000 samples, INT8 log-mel input `1×40×249×1` and scalar sigmoid output. First-party model, frontend, threshold and capture source match the frozen application. Original files, inventory and historical reports were preserved. See [exact image comparison](ROOT_CAUSE_AND_SOURCE_EVIDENCE.md) and [owner decision](NEXT_EXPERIMENT_AND_DECISION.md).
