# Physical failure baseline

2026-12-07. This file freezes what was observed on the board and what this work started from. The observation is the owner's report, recorded in [the first-run record](../birdhouse_v1_first_capture_20261207/PHYSICAL_MODEL_INIT_FAILURE_20261207.md). Nothing in this work touched the board.

## What was observed

Installed build `BHF1-1a2f50dce4f6e80a` (boot-first profile). After a matching identity reply:

| Sent once | Reply | Red LED afterwards |
|---|---|---|
| `AT+BIRDDMA=1` | `BIRDHOUSE DMA arm_rc=0 capture_queued=0` | three blips |
| `AT+BIRDRUN=1` | the three lines below | four blips |

```text
BIRDHOUSE MODEL status=ALLOCATE_TENSORS arena_size=262144 arena_used=0
BIRDHOUSE RUN queued=0 rc=-6
BIRDHOUSE GATE refused=model_init
```

## What this establishes

- The run command marks the single attempt as used, brings the model up, and initialises the PDM only if that succeeds (`RunOnce` in `bf_console.cc`). The model bring-up failed, so there was **no PDM initialisation, no capture and no inference**. The failure cannot be attributed to the PDM.
- The status names the stage: the interpreter's `AllocateTensors` did not return success.
- `arena_used=0` is **not a measurement**. The earlier wrapper records the figure only after a successful bring-up.
- The attempt is used. The installed image allows no second one in this boot.

Not established by the observation alone: why `AllocateTensors` failed. That is the subject of [root cause and fix](ROOT_CAUSE_AND_FIX.md).

## Board state

Left as observed: powered, four blips, no further command. No `AT+BIRDDMA?`, reset, replug, flash or retry was authorised or done. This work had no device access of any kind: no serial port, no USB enumeration, no Windows execution.

## Starting point of this work

| Item | Value |
|---|---|
| Evidence commit | `4c51357c6e9d914dd3e7aef5014d4c6c69d76efd` |
| Earlier engineering and readiness | `0acb7bb1661baa13d3313f93e3a417c9f9cc2e42` |
| Full firmware engineering pin | `8a8c7779212b5372fb028d7b6b37504e45218c6a` |
| SDK pin | `9dc2370d4dc269dc4bcafcf0354b8f745d08801f` |
| Frozen model | 59,760 bytes, SHA-256 `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55` |

The firmware sources of the installed build (`firmware/himax_arc/birdhouse`, `firmware/himax_arc/boot_first`, `firmware/model`) are unchanged by this work; a test compares them with the evidence commit.

### Preserved artifacts, verified before use

All are private copies inside this worktree. Each hash equals the value in the earlier published reports.

| Artifact | Bytes | SHA-256 |
|---|---|---|
| Installed UF2 (`boot-first-20261207-OFFLINE_ONLY/package-s1`) | 958,464 | `e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58` |
| Installed ELF (`boot-first-20261207-OFFLINE_ONLY/arc-s1`) | | `279314a6b394597a14c19d5ee37a101350a7ddc218e1fdba09cbe0be532a0e63` |
| Original full application UF2 | 1,260,032 | `0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8` |
| Original full application ELF | | `3e350b171ed79ae9cdc96d635475b9f6de921288adbc29aab34905d96db41eee` |
| Boot Probe UF2 | 385,024 | `fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6` |
| Boot Probe ELF | | `18a844194f2af0c97668c0fb588e8326a1f1cf404a1ab95d3ecdc12740d87bdb` |
| UART probe UF2 | 385,536 | `ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb` |
| UART probe ELF | | `86b8c91d5863cfcc83240d0fb0adc4fb4a5b5e5c9fb5ace0d04345d1d25864a5` |

Rebuilding each of the four earlier build modes from the current sources, with the wrapper as changed by this work, gives the same four ELFs byte for byte, and packaging the rebuilt boot-first ELF gives the installed UF2 byte for byte ([offline validation](OFFLINE_BUILD_VALIDATION.md#earlier-build-modes-are-unaffected)).

## Isolation

This is an independent replication from the evidence commit. It was done in its own Git worktree with its own copies of the pinned SDK, the ARC toolchain and the selected historical artifacts. The main checkout and the other agent's work were not entered, read, built in or changed. A scan of the private tree found 8 symbolic links: none absolute, none resolving outside the worktree, none broken.
