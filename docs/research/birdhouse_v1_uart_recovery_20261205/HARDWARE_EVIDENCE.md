# Physical evidence through the BL702 update

**2026-12-05, Vilnius.** The owner supplied every board and Windows observation below. The engineering session used local files, compilers, public documentation and offline mocks. The last reported state is a connected board running the repeating Boot Probe signature.

| Order | Owner-reported observation | Evidentiary limit |
|---|---|---|
| 1 · original Birdhouse | One host-level UF2 copy succeeded. COM6 enumerated. The completed 921600/8N1 AT+BIRDINFO? test (CR, no handshake, DTR/RTS false) returned empty text. | USB enumeration identifies a functioning bridge interface. Original Himax entry and AT initialization were unobserved. |
| 2 · original Birdhouse | A 20 s receive-only **raw-byte** listener with one manual RESET/K1 ended with RX_BYTES=0. No visible LED change or USB disconnect. No microphone run. | Valid zero host-byte count for this window. Physical reset propagation and TX activity were unmeasured. |
| 3 · Boot Probe | Windows hash and size matched. Owner double-pressed BOOT, copied the verified file once, heard USB disconnect. COM6 returned. Repeating **two red flashes roughly every 1.5 s** beside the blue/User LED matched the unique implemented pattern. | Strong evidence of this probe reaching its Himax main loop. The LED precedes the conditional UART call. |
| 4 · prior bridge | One 15 s COM6 receive-only ReadExisting loop, 921600/8N1, no handshake, DTR/RTS false, no reset, returned empty text throughout. | Decoded-text observation. No raw byte count or independent LED record specifically during the open. |
| 5 · bridge programming | Owner separately authorized and performed the official Seeed v2.0.1 update. BLDevCube 1.6.6, MCU BL702/704/706, BOOT held during USB connection, ROM UART on COM9 at 2000000, crystal 32M, image at 0x2000, bootinfo at 0x0, chip erase enabled. At 17:41:30–17:41:56 local time an initial sync retry preceded successful handshake, loader execution, chip erase, programming and hash verification of both regions. Tool ended with Program Finished / All Success. | Tool-reported programming verification. COM9 and 2 Mbaud describe the updater. No independent post-boot runtime version readout or exact rollback of the old bridge. |
| 6 · normal power-up | Owner closed the tool, power-cycled normally, heard USB connect, reported COM6 OK and the same recurring two red flashes. The **same** 15 s listener/settings printed COM6 OPENED, blank output, END. No further board action reported. | A second decoded-text observation, with no reset, raw transcript, or LED observation tied specifically to the open. |

## Immutable file identities

| Item | Bytes | SHA-256 | Basis |
|---|---:|---|---|
| Original Birdhouse UF2 | 1,260,032 | `0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8` | Rehashed locally, 2,461 blocks |
| Boot Probe UF2 | 385,024 | `fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6` | Rehashed locally, 752 blocks |
| Seeed v2.0.1 input | 93,500 | `5b0773315e923ce65b5c033b8b269d7ad396a088940a50f9cfe13ac3972d1d9c` | Owner report and local release file |
| BL bootinfo at 0x0 | 176 | `6b883f545f11275d2c0f3f71f7cb55a64bad7251a768c98d32357873e2842d91` | Tool reported matching host/device hashes |
| Padded image at 0x2000 | 93,504 | `478789c81acd02b2d0ff85bbe4c720c0a49b3dbfbe04f77e3e984376384bcfaa` | Tool reported matching host/device hashes. Locally reproduced by appending four zero bytes to the release. |

Preserved Boot Probe path is `.local-tools/port-himax/postflash-20261205-OFFLINE_ONLY/package-native-verified/out/birdhouse_v1_boot_probe_OFFLINE_ONLY_do_not_deploy.uf2`. Original Birdhouse, Boot Probe, prior reports and vendor checkout were retained. Both chips perform the reported functions. Frames leaving Himax, arrival at BL RX, the original app's boot stage and inference are unverified. An old bridge version alone is insufficient to explain both quiet observations. P4 remains open for the original app and P1 permanent quarantine remains in effect. [First transfer](../birdhouse_v1_postflash_diagnosis_20261205/FIRST_FLASH_EVIDENCE.md) · [P1](../birdhouse_v1_pdm_safety_20261113/P1_ISR_STOP_RACE_REMEDIATION.md) · [P4](../birdhouse_v1_pdm_safety_20261113/P4_BOOT_ISR_POLLING_DECISION.md)
